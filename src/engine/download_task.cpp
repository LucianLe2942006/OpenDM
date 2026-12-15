#include "download_task.h"
#include "../common/format.h"
#include "../common/utf8.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winioctl.h>

#include <algorithm>
#include <chrono>
#include <vector>

namespace opendm {

namespace {
constexpr uint64_t kMinInitialSegmentBytes = 256ULL * 1024ULL;
constexpr uint64_t kMinStealRemainingBytes = 512ULL * 1024ULL;
constexpr size_t kIoBufferBytes = 64 * 1024;
} // namespace

DownloadTask::DownloadTask(DownloadItem initial_item, AppSettings settings,
                           RateLimiter* global_limiter, UpdateCallback on_update)
    : item_(std::move(initial_item)),
      settings_(std::move(settings)),
      global_limiter_(global_limiter),
      item_limiter_(item_.speed_limit_kbps),
      on_update_(std::move(on_update)) {}

DownloadTask::~DownloadTask() {
    request_stop(true);
    wait();
}

void DownloadTask::start() {
    if (running_.exchange(true)) return;
    stop_flag_.store(false);
    pause_requested_.store(true);
    runner_ = std::thread(&DownloadTask::run, this);
}

void DownloadTask::request_stop(bool as_pause) {
    pause_requested_.store(as_pause);
    stop_flag_.store(true);
    abort_all_streams();
}

void DownloadTask::wait() {
    if (runner_.joinable()) {
        runner_.join();
    }
}

void DownloadTask::set_item_speed_limit_kbps(uint64_t kbps) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.speed_limit_kbps = kbps;
    }
    item_limiter_.set_limit_kbps(kbps);
}

void DownloadTask::update_settings(const AppSettings& settings) {
    std::lock_guard<std::mutex> lk(mu_);
    settings_ = settings;
}

DownloadItem DownloadTask::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return item_;
}

void DownloadTask::register_stream(HttpStream* s) {
    std::lock_guard<std::mutex> lk(streams_mu_);
    active_streams_.push_back(s);
}

void DownloadTask::unregister_stream(HttpStream* s) {
    std::lock_guard<std::mutex> lk(streams_mu_);
    active_streams_.erase(std::remove(active_streams_.begin(), active_streams_.end(), s), active_streams_.end());
}

void DownloadTask::abort_all_streams() {
    std::lock_guard<std::mutex> lk(streams_mu_);
    for (HttpStream* s : active_streams_) {
        if (s) s->abort();
    }
}

void DownloadTask::notify() {
    if (on_update_) {
        on_update_(snapshot());
    }
}

bool DownloadTask::prepare_part_file(const std::wstring& part_path, uint64_t total_size, std::string& err) {
    HANDLE h = CreateFileW(part_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        err = "Cannot open part file (Win32 error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (total_size > 0) {
        DWORD br = 0;
        DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &br, nullptr); // Ignore on FAT32
        LARGE_INTEGER cur_sz{};
        if (GetFileSizeEx(h, &cur_sz) && static_cast<uint64_t>(cur_sz.QuadPart) != total_size) {
            uint64_t existing = (cur_sz.QuadPart > 0) ? static_cast<uint64_t>(cur_sz.QuadPart) : 0ULL;
            if (total_size > existing) {
                uint64_t needed = total_size - existing;
                std::wstring dir_w = part_path;
                size_t slash = dir_w.find_last_of(L"\\/");
                if (slash != std::wstring::npos) {
                    dir_w.resize(slash + 1);
                } else {
                    dir_w = L".";
                }
                ULARGE_INTEGER free_avail{};
                if (GetDiskFreeSpaceExW(dir_w.c_str(), &free_avail, nullptr, nullptr) &&
                    free_avail.QuadPart < needed) {
                    err = "Insufficient disk space (need " + format_bytes(needed) +
                          ", free " + format_bytes(free_avail.QuadPart) + ")";
                    CloseHandle(h);
                    return false;
                }
            }
            LARGE_INTEGER target{};
            target.QuadPart = static_cast<LONGLONG>(total_size);
            if (!SetFilePointerEx(h, target, nullptr, FILE_BEGIN) || !SetEndOfFile(h)) {
                err = "Failed to pre-allocate part file (Win32 error " + std::to_string(GetLastError()) + ")";
                CloseHandle(h);
                return false;
            }
        }
    }
    CloseHandle(h);
    return true;
}

void DownloadTask::init_segments_locked() {
    if (item_.total_size == 0 || !item_.resumable) {
        item_.segments.clear();
        SegmentState seg;
        seg.id = 1;
        seg.start = 0;
        seg.end = (item_.total_size > 0) ? (item_.total_size - 1) : UINT64_MAX;
        seg.downloaded = 0;
        seg.status_text = "Connecting...";
        item_.segments.push_back(std::move(seg));
        item_.downloaded_size = 0;
        return;
    }

    if (!item_.segments.empty()) {
        // Validate existing segments fit total_size
        uint64_t sum = 0;
        bool valid = true;
        for (const auto& s : item_.segments) {
            if (s.end < s.start || s.end >= item_.total_size) {
                valid = false;
                break;
            }
            uint64_t len = s.end - s.start + 1;
            sum += std::min(s.downloaded, len);
        }
        if (valid) {
            item_.downloaded_size = sum;
            return;
        }
    }

    int conns = std::max(1, std::min(32, item_.max_connections));
    uint64_t max_parts = std::max<uint64_t>(1, item_.total_size / kMinInitialSegmentBytes);
    int actual_parts = static_cast<int>(std::min<uint64_t>(static_cast<uint64_t>(conns), max_parts));
    if (actual_parts < 1) actual_parts = 1;

    item_.segments.clear();
    uint64_t base = item_.total_size / static_cast<uint64_t>(actual_parts);
    uint64_t rem = item_.total_size % static_cast<uint64_t>(actual_parts);
    uint64_t offset = 0;
    for (int i = 0; i < actual_parts; ++i) {
        uint64_t chunk = base + (static_cast<uint64_t>(i) < rem ? 1ULL : 0ULL);
        SegmentState seg;
        seg.id = static_cast<uint32_t>(i + 1);
        seg.start = offset;
        seg.end = offset + chunk - 1;
        seg.downloaded = 0;
        seg.status_text = "Queued";
        offset += chunk;
        item_.segments.push_back(std::move(seg));
    }
    item_.downloaded_size = 0;
}

void DownloadTask::worker_loop(size_t seg_idx, const std::wstring& part_path,
                               const std::string& effective_url, const HttpRequestOptions& base_opts) {
    HANDLE hFile = CreateFileW(part_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        std::lock_guard<std::mutex> lk(mu_);
        if (seg_idx < item_.segments.size()) {
            item_.segments[seg_idx].status_text = "File open error";
        }
        return;
    }

    std::vector<uint8_t> buf(kIoBufferBytes);
    int max_retries = 5;
    int retry_delay = 3;
    {
        std::lock_guard<std::mutex> lk(mu_);
        max_retries = std::max(0, settings_.max_retries);
        retry_delay = std::max(1, settings_.retry_delay_sec);
    }

    size_t cur_idx = seg_idx;
    while (!stop_flag_.load(std::memory_order_relaxed)) {
        uint64_t seg_start = 0;
        uint64_t seg_end = 0;
        uint64_t seg_dl = 0;
        bool resumable = false;
        uint64_t total_size = 0;

        {
            std::lock_guard<std::mutex> lk(mu_);
            if (cur_idx >= item_.segments.size()) break;
            auto& seg = item_.segments[cur_idx];
            seg_start = seg.start;
            seg_end = seg.end;
            seg_dl = seg.downloaded;
            resumable = item_.resumable;
            total_size = item_.total_size;

            if (seg_end != UINT64_MAX && seg_dl >= (seg_end - seg_start + 1)) {
                seg.status_text = "Complete";
                // Try dynamic work-stealing from the active segment with most remaining bytes
                size_t victim = SIZE_MAX;
                uint64_t best_rem = kMinStealRemainingBytes - 1;
                for (size_t i = 0; i < item_.segments.size(); ++i) {
                    const auto& cand = item_.segments[i];
                    if (cand.end == UINT64_MAX) continue;
                    uint64_t len = cand.end - cand.start + 1;
                    if (cand.downloaded < len) {
                        uint64_t rem = len - cand.downloaded;
                        if (rem > best_rem) {
                            best_rem = rem;
                            victim = i;
                        }
                    }
                }
                if (victim == SIZE_MAX) {
                    break; // Nothing left to steal
                }
                auto& v = item_.segments[victim];
                uint64_t v_pos = v.start + v.downloaded;
                uint64_t v_rem = (v.end + 1) - v_pos;
                uint64_t mid = v_pos + (v_rem / 2);
                uint64_t old_end = v.end;
                v.end = mid - 1;

                SegmentState stolen;
                stolen.id = static_cast<uint32_t>(item_.segments.size() + 1);
                stolen.start = mid;
                stolen.end = old_end;
                stolen.downloaded = 0;
                stolen.status_text = "Connecting...";
                item_.segments.push_back(std::move(stolen));
                cur_idx = item_.segments.size() - 1;
                continue;
            }
            seg.status_text = "Connecting...";
        }

        int attempt = 0;
        bool segment_finished_or_aborted = false;
        bool worker_exit = false;
        while (!stop_flag_.load(std::memory_order_relaxed) && !segment_finished_or_aborted) {
            uint64_t req_start = 0;
            uint64_t req_end = UINT64_MAX;
            bool use_range = false;
            {
                std::lock_guard<std::mutex> lk(mu_);
                const auto& seg = item_.segments[cur_idx];
                if (seg.end != UINT64_MAX && seg.downloaded >= (seg.end - seg.start + 1)) {
                    segment_finished_or_aborted = true;
                    break;
                }
                req_start = seg.start + seg.downloaded;
                req_end = seg.end;
                use_range = resumable && (total_size > 0);
            }

            uint64_t max_chunk = max_range_chunk_bytes_.load(std::memory_order_relaxed);
            uint64_t req_chunk_end = (use_range && max_chunk > 0 && req_end != UINT64_MAX)
                ? std::min(req_end, req_start + max_chunk - 1)
                : req_end;

            std::string err;
            auto stream = HttpClient::open_range_stream(effective_url, base_opts, use_range, req_start, req_chunk_end, &err);
            if (!stream) {
                if (stop_flag_.load(std::memory_order_relaxed)) break;
                if (++attempt > max_retries) {
                    std::lock_guard<std::mutex> lk(mu_);
                    item_.segments[cur_idx].speed_bps = 0.0;
                    item_.segments[cur_idx].status_text = err.empty() ? "Connection failed" : err;
                    if (item_.error_message.empty()) item_.error_message = item_.segments[cur_idx].status_text;
                    segment_finished_or_aborted = true;
                    worker_exit = true;
                    break;
                }
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    item_.segments[cur_idx].speed_bps = 0.0;
                    item_.segments[cur_idx].status_text = "Retrying (" + std::to_string(attempt) + ")...";
                }
                int wait_ms = retry_delay * 1000 * attempt;
                for (int w = 0; w < wait_ms && !stop_flag_.load(std::memory_order_relaxed); w += 100) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                continue;
            }

            int sc = stream->status_code();
            if (sc == 403 || sc == 410) {
                std::lock_guard<std::mutex> lk(mu_);
                item_.segments[cur_idx].status_text = "HTTP " + std::to_string(sc) + " (Link expired)";
                item_.error_message = "HTTP " + std::to_string(sc) + " - Link expired. Use Refresh Download Address.";
                stop_flag_.store(true);
                segment_finished_or_aborted = true;
                break;
            }
            if (use_range && req_start > 0 && sc == 200) {
                // Server ignored Range / If-Range changed!
                std::lock_guard<std::mutex> lk(mu_);
                item_.segments[cur_idx].status_text = "Server did not honor Range (200)";
                if (item_.error_message.empty()) {
                    item_.error_message = "Server ignored Range header on resume (file may have changed).";
                }
                stop_flag_.store(true);
                segment_finished_or_aborted = true;
                break;
            }
            if (sc < 200 || sc >= 300) {
                if (++attempt > max_retries) {
                    std::lock_guard<std::mutex> lk(mu_);
                    item_.segments[cur_idx].status_text = "HTTP " + std::to_string(sc);
                    if (item_.error_message.empty()) item_.error_message = "HTTP error " + std::to_string(sc);
                    segment_finished_or_aborted = true;
                    worker_exit = true;
                    break;
                }
                continue;
            }

            {
                std::lock_guard<std::mutex> lk(mu_);
                item_.segments[cur_idx].status_text = "Receiving data...";
            }

            register_stream(stream.get());
            bool read_error = false;
            uint64_t bytes_in_req = 0;
            uint64_t win_bytes = 0;
            auto win_tp = std::chrono::steady_clock::now();
            while (!stop_flag_.load(std::memory_order_relaxed)) {
                size_t got = 0;
                std::string rerr;
                if (!stream->read(buf.data(), buf.size(), got, &rerr)) {
                    read_error = !stop_flag_.load(std::memory_order_relaxed);
                    err = rerr;
                    break;
                }
                if (got == 0) {
                    // EOF on HTTP stream
                    break;
                }

                if (!item_limiter_.acquire(got, stop_flag_)) break;
                if (global_limiter_ && !global_limiter_->acquire(got, stop_flag_)) break;

                uint64_t write_offset = 0;
                size_t to_write = 0;
                bool done_seg = false;
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    auto& seg = item_.segments[cur_idx];
                    if (seg.end == UINT64_MAX) {
                        write_offset = seg.start + seg.downloaded;
                        to_write = got;
                        seg.downloaded += to_write;
                        item_.downloaded_size += to_write;
                    } else {
                        uint64_t cur_pos = seg.start + seg.downloaded;
                        if (cur_pos > seg.end) {
                            to_write = 0;
                            done_seg = true;
                        } else {
                            uint64_t rem = (seg.end + 1) - cur_pos;
                            to_write = static_cast<size_t>(std::min<uint64_t>(rem, got));
                            write_offset = cur_pos;
                            seg.downloaded += to_write;
                            item_.downloaded_size += to_write;
                            if (seg.downloaded >= (seg.end - seg.start + 1)) {
                                seg.status_text = "Complete";
                                done_seg = true;
                            }
                        }
                    }
                }

                if (to_write > 0) {
                    LARGE_INTEGER li{};
                    li.QuadPart = static_cast<LONGLONG>(write_offset);
                    if (!SetFilePointerEx(hFile, li, nullptr, FILE_BEGIN)) {
                        std::lock_guard<std::mutex> lk(mu_);
                        item_.error_message = "Disk seek error (" + std::to_string(GetLastError()) + ")";
                        stop_flag_.store(true);
                        break;
                    }
                    DWORD written = 0;
                    if (!WriteFile(hFile, buf.data(), static_cast<DWORD>(to_write), &written, nullptr) ||
                        written != to_write) {
                        std::lock_guard<std::mutex> lk(mu_);
                        item_.error_message = "Disk write error (" + std::to_string(GetLastError()) + ")";
                        stop_flag_.store(true);
                        break;
                    }
                    bytes_in_req += to_write;
                    win_bytes += to_write;
                    auto now = std::chrono::steady_clock::now();
                    double dt = std::chrono::duration<double>(now - win_tp).count();
                    if (dt >= 0.45) {
                        double seg_bps = static_cast<double>(win_bytes) / dt;
                        {
                            std::lock_guard<std::mutex> lk(mu_);
                            if (cur_idx < item_.segments.size()) {
                                item_.segments[cur_idx].speed_bps = seg_bps;
                            }
                        }
                        win_bytes = 0;
                        win_tp = now;
                    }
                }
                if (done_seg) break;
            }
            unregister_stream(stream.get());
            stream.reset();

            {
                std::lock_guard<std::mutex> lk(mu_);
                if (cur_idx < item_.segments.size()) {
                    item_.segments[cur_idx].speed_bps = 0.0;
                }
            }

            if (stop_flag_.load(std::memory_order_relaxed)) break;

            bool needs_more = false;
            {
                std::lock_guard<std::mutex> lk(mu_);
                auto& seg = item_.segments[cur_idx];
                if (seg.end == UINT64_MAX) {
                    if (!read_error) {
                        seg.status_text = "Complete";
                        if (item_.total_size == 0) {
                            item_.total_size = seg.downloaded;
                        }
                        if (seg.downloaded > 0) {
                            seg.end = seg.start + seg.downloaded - 1;
                        }
                        segment_finished_or_aborted = true;
                        worker_exit = true;
                    } else {
                        if (!use_range) {
                            seg.downloaded = 0;
                            item_.downloaded_size = 0;
                        }
                        needs_more = true;
                    }
                } else {
                    if (seg.downloaded >= (seg.end - seg.start + 1)) {
                        seg.status_text = "Complete";
                        segment_finished_or_aborted = true;
                    } else {
                        needs_more = true;
                    }
                }
            }

            if (needs_more) {
                if (!read_error && max_chunk > 0 && bytes_in_req > 0) {
                    attempt = 0;
                } else if (bytes_in_req >= 65536) {
                    attempt = 0;
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                } else if (++attempt > max_retries) {
                    std::lock_guard<std::mutex> lk(mu_);
                    item_.segments[cur_idx].status_text = err.empty() ? "Disconnected" : err;
                    if (item_.error_message.empty()) item_.error_message = item_.segments[cur_idx].status_text;
                    segment_finished_or_aborted = true;
                    worker_exit = true;
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                }
            }
        }
        if (worker_exit) break;
    }

    CloseHandle(hFile);
}

void DownloadTask::run() {
    std::string url_to_use;
    std::string save_dir;
    std::string filename;
    HttpRequestOptions opts;
    bool need_probe = false;

    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.status = DownloadStatus::Probing;
        item_.error_message.clear();
        item_.last_try_at = current_unix_timestamp();
        url_to_use = item_.final_url.empty() ? item_.url : item_.final_url;
        save_dir = item_.save_dir;
        filename = item_.filename;
        opts = make_http_options(item_, settings_);
        need_probe = (item_.total_size == 0 && item_.downloaded_size == 0) || item_.segments.empty();
    }
    notify();

    if (need_probe && !stop_flag_.load()) {
        ProbeResult pr = HttpClient::probe_url(url_to_use, opts);
        if (stop_flag_.load()) {
            {
                std::lock_guard<std::mutex> lk(mu_);
                item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
                running_.store(false);
            }
            notify();
            return;
        }
        if (!pr.ok) {
            {
                std::lock_guard<std::mutex> lk(mu_);
                item_.status = DownloadStatus::Error;
                item_.error_message = pr.error_message;
                running_.store(false);
            }
            notify();
            return;
        }
        std::lock_guard<std::mutex> lk(mu_);
        if (!pr.final_url.empty()) item_.final_url = pr.final_url;
        url_to_use = item_.final_url.empty() ? item_.url : item_.final_url;
        if (!item_.custom_filename || item_.filename.empty() || item_.filename == "download.bin") {
            if (!pr.suggested_filename.empty()) {
                item_.filename = ensure_unique_filepath(item_.save_dir, pr.suggested_filename);
                item_.custom_filename = true;
            }
        }
        item_.total_size = pr.total_size;
        item_.resumable = pr.resumable;
        item_.etag = pr.etag;
        item_.last_modified = pr.last_modified;
        item_.is_hls = pr.is_hls;
        filename = item_.filename;
    }

    if (save_dir.empty()) {
        std::lock_guard<std::mutex> lk(mu_);
        save_dir = settings_.default_save_dir;
        item_.save_dir = save_dir;
    }
    std::wstring wdir = utf8_to_wide(save_dir);
    ensure_directory_exists_w(wdir);

    std::wstring final_path = join_path_w(wdir, utf8_to_wide(filename));
    std::wstring part_path = final_path + L".opendm.part";

    uint64_t total_sz = 0;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (send_if_range_.load(std::memory_order_relaxed)) {
            if (!item_.etag.empty()) opts.if_range = item_.etag;
            else if (!item_.last_modified.empty()) opts.if_range = item_.last_modified;
        }

        init_segments_locked();
        total_sz = item_.total_size;
        item_.status = DownloadStatus::Downloading;
    }

    std::string prep_err;
    if (!prepare_part_file(part_path, total_sz, prep_err)) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.status = DownloadStatus::Error;
            item_.error_message = prep_err;
            running_.store(false);
        }
        notify();
        return;
    }
    notify();

    // Launch worker threads (only for incomplete segments)
    std::vector<std::thread> workers;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (size_t i = 0; i < item_.segments.size(); ++i) {
            const auto& seg = item_.segments[i];
            bool done = (seg.end != UINT64_MAX && seg.downloaded >= (seg.end - seg.start + 1));
            if (!done) {
                workers.emplace_back(&DownloadTask::worker_loop, this, i, part_path, url_to_use, opts);
            }
        }
    }

    // Monitor speed & ETA until all workers exit
    std::atomic<bool> monitor_done{false};
    std::thread monitor([&]() {
        uint64_t last_bytes = snapshot().downloaded_size;
        auto last_tp = std::chrono::steady_clock::now();
        double smoothed_bps = 0.0;

        while (!monitor_done.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            if (monitor_done.load()) break;

            auto now = std::chrono::steady_clock::now();
            double dt = std::chrono::duration<double>(now - last_tp).count();
            if (dt <= 0.05) continue;

            uint64_t cur_bytes = 0;
            uint64_t tot = 0;
            {
                std::lock_guard<std::mutex> lk(mu_);
                cur_bytes = item_.downloaded_size;
                tot = item_.total_size;
                uint64_t delta = (cur_bytes >= last_bytes) ? (cur_bytes - last_bytes) : 0;
                double inst = static_cast<double>(delta) / dt;
                smoothed_bps = (smoothed_bps <= 0.0) ? inst : (smoothed_bps * 0.65 + inst * 0.35);
                item_.current_speed_bps = smoothed_bps;
                if (tot > cur_bytes && smoothed_bps > 1.0) {
                    item_.eta_seconds = static_cast<int64_t>(static_cast<double>(tot - cur_bytes) / smoothed_bps);
                } else {
                    item_.eta_seconds = -1;
                }
            }
            last_bytes = cur_bytes;
            last_tp = now;
            notify();
        }
    });

    for (auto& w : workers) {
        if (w.joinable()) w.join();
    }
    monitor_done.store(true);
    if (monitor.joinable()) monitor.join();

    bool completed = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.current_speed_bps = 0.0;
        item_.eta_seconds = -1;
        for (auto& s : item_.segments) {
            s.speed_bps = 0.0;
        }

        if (stop_flag_.load()) {
            if (!item_.error_message.empty()) {
                item_.status = DownloadStatus::Error;
            } else {
                item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
            }
        } else if (!item_.error_message.empty()) {
            item_.status = DownloadStatus::Error;
        } else {
            bool all_done = !item_.segments.empty();
            for (const auto& s : item_.segments) {
                if (s.end != UINT64_MAX && s.downloaded < (s.end - s.start + 1)) {
                    all_done = false;
                    break;
                }
            }
            if (all_done) {
                if (item_.total_size == 0) item_.total_size = item_.downloaded_size;
                completed = true;
            } else {
                item_.status = DownloadStatus::Error;
                if (item_.error_message.empty()) item_.error_message = "Incomplete transfer";
            }
        }
    }

    if (completed) {
        if (!MoveFileExW(part_path.c_str(), final_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            std::lock_guard<std::mutex> lk(mu_);
            item_.status = DownloadStatus::Error;
            item_.error_message = "Failed to finalize output file (Win32 error " + std::to_string(GetLastError()) + ")";
        } else {
            std::lock_guard<std::mutex> lk(mu_);
            item_.status = DownloadStatus::Completed;
            item_.error_message.clear();
        }
    }

    running_.store(false);
    notify();
}

} // namespace opendm
