#include "hls_downloader.h"
#include "../common/format.h"
#include "../common/utf8.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <sstream>

namespace opendm {

static std::string get_attr_value(const std::string& attrs, const std::string& key) {
    std::string upper_attrs = ascii_upper(attrs);
    std::string target = ascii_upper(key) + "=";
    size_t pos = upper_attrs.find(target);
    if (pos == std::string::npos) return {};
    size_t vs = pos + target.size();
    if (vs >= attrs.size()) return {};
    if (attrs[vs] == '"') {
        size_t ve = attrs.find('"', vs + 1);
        return (ve == std::string::npos) ? attrs.substr(vs + 1) : attrs.substr(vs + 1, ve - vs - 1);
    }
    size_t ve = attrs.find(',', vs);
    return trim_ascii(ve == std::string::npos ? attrs.substr(vs) : attrs.substr(vs, ve - vs));
}

static bool parse_hex_iv(const std::string& hex_in, uint8_t iv[16]) {
    std::string h = trim_ascii(hex_in);
    if (h.rfind("0x", 0) == 0 || h.rfind("0X", 0) == 0) h = h.substr(2);
    if (h.empty() || h.size() > 32) return false;
    while (h.size() < 32) h.insert(0, 1, '0');
    auto hv = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (int i = 0; i < 16; ++i) {
        int hi = hv(h[i * 2]);
        int lo = hv(h[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        iv[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

static void sequence_to_iv(uint64_t seq, uint8_t iv[16]) {
    std::memset(iv, 0, 16);
    for (int i = 0; i < 8; ++i) {
        iv[15 - i] = static_cast<uint8_t>((seq >> (i * 8)) & 0xFF);
    }
}

bool parse_m3u8_playlist(const std::string& content, const std::string& base_url, HlsPlaylist& out) {
    out = HlsPlaylist{};
    std::istringstream iss(content);
    std::string line;
    bool expect_variant_url = false;
    bool expect_seg_url = false;
    HlsVariant pending_var;
    double pending_dur = 0.0;

    bool current_encrypted = false;
    std::string current_key_url;
    bool current_has_iv = false;
    uint8_t current_iv[16]{};
    uint64_t seq = 0;

    while (std::getline(iss, line)) {
        std::string t = trim_ascii(line);
        if (t.empty()) continue;

        if (t[0] == '#') {
            if (t.rfind("#EXT-X-STREAM-INF:", 0) == 0) {
                out.is_master = true;
                std::string attrs = t.substr(18);
                pending_var = HlsVariant{};
                std::string bw = get_attr_value(attrs, "BANDWIDTH");
                if (!bw.empty()) pending_var.bandwidth = std::strtoull(bw.c_str(), nullptr, 10);
                pending_var.resolution = get_attr_value(attrs, "RESOLUTION");
                expect_variant_url = true;
            } else if (t.rfind("#EXT-X-MEDIA-SEQUENCE:", 0) == 0) {
                seq = std::strtoull(trim_ascii(t.substr(22)).c_str(), nullptr, 10);
                out.media_sequence_base = seq;
            } else if (t.rfind("#EXT-X-MAP:", 0) == 0) {
                std::string uri = get_attr_value(t.substr(11), "URI");
                if (!uri.empty()) out.init_map_url = HttpClient::resolve_url(base_url, uri);
            } else if (t.rfind("#EXT-X-KEY:", 0) == 0) {
                std::string attrs = t.substr(11);
                std::string method = ascii_upper(get_attr_value(attrs, "METHOD"));
                if (method == "NONE" || method.empty()) {
                    current_encrypted = false;
                    current_key_url.clear();
                    current_has_iv = false;
                } else if (method == "AES-128") {
                    current_encrypted = true;
                    current_key_url = HttpClient::resolve_url(base_url, get_attr_value(attrs, "URI"));
                    std::string iv_str = get_attr_value(attrs, "IV");
                    current_has_iv = !iv_str.empty() && parse_hex_iv(iv_str, current_iv);
                }
            } else if (t.rfind("#EXTINF:", 0) == 0) {
                std::string rest = t.substr(8);
                size_t comma = rest.find(',');
                std::string dur_s = trim_ascii(comma == std::string::npos ? rest : rest.substr(0, comma));
                pending_dur = std::strtod(dur_s.c_str(), nullptr);
                expect_seg_url = true;
            }
            continue;
        }

        if (expect_variant_url) {
            pending_var.url = HttpClient::resolve_url(base_url, t);
            out.variants.push_back(pending_var);
            expect_variant_url = false;
        } else if (expect_seg_url) {
            HlsSegment seg;
            seg.index = out.segments.size();
            seg.media_sequence = seq++;
            seg.duration_sec = pending_dur;
            seg.url = HttpClient::resolve_url(base_url, t);
            seg.encrypted = current_encrypted;
            seg.key_url = current_key_url;
            seg.has_explicit_iv = current_has_iv;
            if (current_has_iv) {
                std::memcpy(seg.iv, current_iv, 16);
            } else {
                sequence_to_iv(seg.media_sequence, seg.iv);
            }
            out.segments.push_back(std::move(seg));
            expect_seg_url = false;
        }
    }

    return out.is_master ? !out.variants.empty() : !out.segments.empty();
}

static bool aes128_cbc_decrypt(const std::string& ciphertext, const uint8_t key[16],
                               const uint8_t iv_in[16], std::string& plaintext, std::string& err) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0) {
        err = "BCryptOpenAlgorithmProvider(AES) failed";
        return false;
    }
    if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE,
                          reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_CBC)),
                          sizeof(BCRYPT_CHAIN_MODE_CBC), 0) < 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        err = "BCryptSetProperty(CBC) failed";
        return false;
    }

    DWORD key_obj_len = 0, cb = 0;
    BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&key_obj_len), sizeof(DWORD), &cb, 0);
    std::vector<BYTE> key_obj(key_obj_len);
    if (BCryptGenerateSymmetricKey(hAlg, &hKey, key_obj.data(), key_obj_len,
                                   const_cast<PUCHAR>(key), 16, 0) < 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        err = "BCryptGenerateSymmetricKey failed";
        return false;
    }

    uint8_t iv[16];
    std::memcpy(iv, iv_in, 16);
    std::vector<BYTE> out_buf(ciphertext.size() + 16);
    ULONG out_len = 0;
    NTSTATUS st = BCryptDecrypt(hKey,
                                reinterpret_cast<PUCHAR>(const_cast<char*>(ciphertext.data())),
                                static_cast<ULONG>(ciphertext.size()),
                                nullptr, iv, 16,
                                out_buf.data(), static_cast<ULONG>(out_buf.size()),
                                &out_len, BCRYPT_BLOCK_PADDING);
    BCryptDestroyKey(hKey);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    if (st < 0) {
        err = "BCryptDecrypt failed";
        return false;
    }
    plaintext.assign(reinterpret_cast<const char*>(out_buf.data()), out_len);
    return true;
}

static bool write_all_w(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    size_t pos = 0;
    bool ok = true;
    while (pos < data.size()) {
        DWORD w = 0;
        if (!WriteFile(h, data.data() + pos, static_cast<DWORD>(data.size() - pos), &w, nullptr) || w == 0) {
            ok = false;
            break;
        }
        pos += w;
    }
    CloseHandle(h);
    return ok;
}

static bool append_file_w(HANDLE hOut, const std::wstring& in_path) {
    HANDLE hIn = CreateFileW(in_path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                             OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hIn == INVALID_HANDLE_VALUE) return false;
    std::vector<BYTE> buf(64 * 1024);
    DWORD r = 0;
    bool ok = true;
    while (ReadFile(hIn, buf.data(), static_cast<DWORD>(buf.size()), &r, nullptr)) {
        if (r == 0) break;
        DWORD w = 0;
        if (!WriteFile(hOut, buf.data(), r, &w, nullptr) || w != r) {
            ok = false;
            break;
        }
    }
    CloseHandle(hIn);
    return ok;
}

HlsDownloader::HlsDownloader(DownloadItem initial_item, AppSettings settings,
                             RateLimiter* global_limiter, UpdateCallback on_update)
    : item_(std::move(initial_item)),
      settings_(std::move(settings)),
      global_limiter_(global_limiter),
      item_limiter_(item_.speed_limit_kbps),
      on_update_(std::move(on_update)) {}

HlsDownloader::~HlsDownloader() {
    request_stop(true);
    wait();
}

void HlsDownloader::start() {
    if (running_.exchange(true)) return;
    stop_flag_.store(false);
    pause_requested_.store(true);
    runner_ = std::thread(&HlsDownloader::run, this);
}

void HlsDownloader::request_stop(bool as_pause) {
    pause_requested_.store(as_pause);
    stop_flag_.store(true);
}

void HlsDownloader::wait() {
    if (runner_.joinable()) runner_.join();
}

void HlsDownloader::set_item_speed_limit_kbps(uint64_t kbps) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.speed_limit_kbps = kbps;
    }
    item_limiter_.set_limit_kbps(kbps);
}

void HlsDownloader::update_settings(const AppSettings& settings) {
    std::lock_guard<std::mutex> lk(mu_);
    settings_ = settings;
}

DownloadItem HlsDownloader::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return item_;
}

void HlsDownloader::notify() {
    if (on_update_) on_update_(snapshot());
}

void HlsDownloader::run() {
    std::string url;
    HttpRequestOptions opts;
    int variant_idx = -1;
    std::string save_dir;
    std::string filename;
    std::string temp_root;

    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.status = DownloadStatus::Probing;
        item_.error_message.clear();
        item_.last_try_at = current_unix_timestamp();
        url = item_.final_url.empty() ? item_.url : item_.final_url;
        opts = make_http_options(item_, settings_);
        variant_idx = item_.hls_variant_index;
        save_dir = item_.save_dir.empty() ? settings_.default_save_dir : item_.save_dir;
        temp_root = settings_.temp_dir;
        if (item_.filename.empty() || item_.filename == "download.bin") {
            item_.filename = "stream_" + std::to_string(item_.id) + ".ts";
        }
        filename = item_.filename;
    }
    notify();

    std::string body, final_url, ct, err;
    if (!HttpClient::get_bytes(url, opts, body, 8 * 1024 * 1024, &final_url, &ct, nullptr, &err)) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (stop_flag_.load()) {
                item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
            } else {
                item_.status = DownloadStatus::Error;
                item_.error_message = err.empty() ? "Failed to download HLS playlist" : err;
            }
            running_.store(false);
        }
        notify();
        return;
    }

    HlsPlaylist pl;
    if (!parse_m3u8_playlist(body, final_url, pl)) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.status = DownloadStatus::Error;
            item_.error_message = "Invalid or empty M3U8 playlist";
            running_.store(false);
        }
        notify();
        return;
    }

    if (pl.is_master) {
        std::sort(pl.variants.begin(), pl.variants.end(),
                  [](const HlsVariant& a, const HlsVariant& b) { return a.bandwidth > b.bandwidth; });
        size_t pick = (variant_idx >= 0 && static_cast<size_t>(variant_idx) < pl.variants.size())
                          ? static_cast<size_t>(variant_idx)
                          : 0;
        std::string media_body, media_url;
        if (!HttpClient::get_bytes(pl.variants[pick].url, opts, media_body, 8 * 1024 * 1024, &media_url, nullptr, nullptr, &err)) {
            {
                std::lock_guard<std::mutex> lk(mu_);
                if (stop_flag_.load()) {
                    item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
                } else {
                    item_.status = DownloadStatus::Error;
                    item_.error_message = err.empty() ? "Failed to download HLS variant playlist" : err;
                }
                running_.store(false);
            }
            notify();
            return;
        }
        HlsPlaylist media_pl;
        if (!parse_m3u8_playlist(media_body, media_url, media_pl) || media_pl.segments.empty()) {
            {
                std::lock_guard<std::mutex> lk(mu_);
                item_.status = DownloadStatus::Error;
                item_.error_message = "Empty HLS media playlist";
                running_.store(false);
            }
            notify();
            return;
        }
        pl = std::move(media_pl);
    }

    std::wstring wsave_dir = utf8_to_wide(save_dir);
    ensure_directory_exists_w(wsave_dir);

    std::wstring seg_dir = join_path_w(utf8_to_wide(temp_root.empty() ? save_dir : temp_root),
                                       L"hls_" + std::to_wstring(item_.id));
    ensure_directory_exists_w(seg_dir);

    // Fetch unique AES-128 keys
    std::map<std::string, std::vector<uint8_t>> key_cache;
    for (const auto& s : pl.segments) {
        if (stop_flag_.load()) break;
        if (s.encrypted && !s.key_url.empty() && key_cache.find(s.key_url) == key_cache.end()) {
            std::string key_bytes;
            if (!HttpClient::get_bytes(s.key_url, opts, key_bytes, 4096, nullptr, nullptr, nullptr, &err) ||
                key_bytes.size() != 16) {
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    if (stop_flag_.load()) {
                        item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
                    } else {
                        item_.status = DownloadStatus::Error;
                        item_.error_message = "Failed to fetch HLS AES-128 key";
                    }
                    running_.store(false);
                }
                notify();
                return;
            }
            key_cache[s.key_url] = std::vector<uint8_t>(key_bytes.begin(), key_bytes.end());
        }
    }

    int workers_n = 4;
    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.status = DownloadStatus::Downloading;
        item_.total_size = pl.segments.size(); // track progress by segments until final byte count
        item_.downloaded_size = 0;
        item_.segments.clear();
        workers_n = std::max(1, std::min(8, item_.max_connections));
        for (size_t i = 0; i < pl.segments.size(); ++i) {
            SegmentState st;
            st.id = static_cast<uint32_t>(i + 1);
            st.start = i;
            st.end = i;
            st.downloaded = 0;
            st.status_text = "Queued";
            item_.segments.push_back(std::move(st));
        }
    }
    notify();

    // Optional init map segment (fMP4 HLS)
    std::wstring init_path;
    if (!pl.init_map_url.empty() && !stop_flag_.load()) {
        std::string init_data;
        if (HttpClient::get_bytes(pl.init_map_url, opts, init_data, 16 * 1024 * 1024)) {
            init_path = join_path_w(seg_dir, L"init.mp4");
            write_all_w(init_path, init_data);
        }
    }

    std::atomic<size_t> next_seg{0};
    std::atomic<uint64_t> bytes_dl{0};
    std::atomic<size_t> done_count{0};
    std::mutex err_mu;
    std::string fatal_err;

    auto worker_fn = [&]() {
        while (!stop_flag_.load()) {
            size_t idx = next_seg.fetch_add(1);
            if (idx >= pl.segments.size()) break;

            wchar_t name_buf[32];
            std::swprintf(name_buf, 32, L"seg_%06zu.ts", idx);
            std::wstring seg_path = join_path_w(seg_dir, name_buf);

            // Resume skip if segment already saved
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (GetFileAttributesExW(seg_path.c_str(), GetFileExInfoStandard, &fad) &&
                (fad.nFileSizeLow > 0 || fad.nFileSizeHigh > 0)) {
                uint64_t fsz = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
                bytes_dl.fetch_add(fsz);
                size_t dc = done_count.fetch_add(1) + 1;
                std::lock_guard<std::mutex> lk(mu_);
                item_.downloaded_size = dc;
                item_.segments[idx].downloaded = 1;
                item_.segments[idx].status_text = "Complete";
                continue;
            }

            const auto& seg = pl.segments[idx];
            std::string raw_seg;
            std::string seg_err;
            bool got_ok = false;
            for (int tries = 0; tries < 3 && !stop_flag_.load(); ++tries) {
                if (HttpClient::get_bytes(seg.url, opts, raw_seg, 64 * 1024 * 1024, nullptr, nullptr, nullptr, &seg_err)) {
                    got_ok = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(400));
            }
            if (!got_ok) {
                if (!stop_flag_.load()) {
                    std::lock_guard<std::mutex> lk(err_mu);
                    if (fatal_err.empty()) fatal_err = seg_err.empty() ? "HLS segment failed" : seg_err;
                    stop_flag_.store(true);
                }
                break;
            }

            if (!item_limiter_.acquire(raw_seg.size(), stop_flag_)) break;
            if (global_limiter_ && !global_limiter_->acquire(raw_seg.size(), stop_flag_)) break;

            std::string final_seg;
            if (seg.encrypted) {
                auto kit = key_cache.find(seg.key_url);
                if (kit == key_cache.end() ||
                    !aes128_cbc_decrypt(raw_seg, kit->second.data(), seg.iv, final_seg, seg_err)) {
                    std::lock_guard<std::mutex> lk(err_mu);
                    if (fatal_err.empty()) fatal_err = seg_err.empty() ? "HLS decrypt failed" : seg_err;
                    stop_flag_.store(true);
                    break;
                }
            } else {
                final_seg = std::move(raw_seg);
            }

            if (!write_all_w(seg_path, final_seg)) {
                std::lock_guard<std::mutex> lk(err_mu);
                if (fatal_err.empty()) fatal_err = "Failed to write HLS segment to disk";
                stop_flag_.store(true);
                break;
            }

            bytes_dl.fetch_add(final_seg.size());
            size_t dc = done_count.fetch_add(1) + 1;
            {
                std::lock_guard<std::mutex> lk(mu_);
                item_.downloaded_size = dc;
                item_.segments[idx].downloaded = 1;
                item_.segments[idx].status_text = "Complete";
            }
        }
    };

    std::vector<std::thread> threads;
    for (int i = 0; i < workers_n; ++i) threads.emplace_back(worker_fn);

    std::atomic<bool> mon_stop{false};
    std::thread mon([&]() {
        uint64_t prev_b = 0;
        auto prev_t = std::chrono::steady_clock::now();
        while (!mon_stop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            if (mon_stop.load()) break;
            auto now = std::chrono::steady_clock::now();
            double dt = std::chrono::duration<double>(now - prev_t).count();
            uint64_t cur_b = bytes_dl.load();
            if (dt > 0.05) {
                std::lock_guard<std::mutex> lk(mu_);
                item_.current_speed_bps = static_cast<double>(cur_b - prev_b) / dt;
            }
            prev_b = cur_b;
            prev_t = now;
            notify();
        }
    });

    for (auto& t : threads) if (t.joinable()) t.join();
    mon_stop.store(true);
    if (mon.joinable()) mon.join();

    if (stop_flag_.load() || !fatal_err.empty()) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.current_speed_bps = 0.0;
            if (stop_flag_.load()) {
                item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
            } else {
                item_.status = DownloadStatus::Error;
                item_.error_message = fatal_err;
            }
            running_.store(false);
        }
        notify();
        return;
    }

    // Assemble segments sequentially into output file
    std::wstring out_path = join_path_w(wsave_dir, utf8_to_wide(filename));
    std::wstring part_ts = out_path + L".opendm.part";
    HANDLE hOut = CreateFileW(part_ts.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hOut == INVALID_HANDLE_VALUE) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.status = DownloadStatus::Error;
            item_.error_message = "Failed to create output stream file";
            running_.store(false);
        }
        notify();
        return;
    }

    bool merge_ok = true;
    if (!init_path.empty()) {
        merge_ok = append_file_w(hOut, init_path);
    }
    for (size_t idx = 0; idx < pl.segments.size() && merge_ok; ++idx) {
        wchar_t name_buf[32];
        std::swprintf(name_buf, 32, L"seg_%06zu.ts", idx);
        merge_ok = append_file_w(hOut, join_path_w(seg_dir, name_buf));
    }
    LARGE_INTEGER final_sz{};
    GetFileSizeEx(hOut, &final_sz);
    CloseHandle(hOut);

    if (!merge_ok || !MoveFileExW(part_ts.c_str(), out_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.status = DownloadStatus::Error;
            item_.error_message = "Failed to assemble HLS output";
            running_.store(false);
        }
        notify();
        return;
    }

    // Cleanup temp segment files
    if (!init_path.empty()) DeleteFileW(init_path.c_str());
    for (size_t idx = 0; idx < pl.segments.size(); ++idx) {
        wchar_t name_buf[32];
        std::swprintf(name_buf, 32, L"seg_%06zu.ts", idx);
        DeleteFileW(join_path_w(seg_dir, name_buf).c_str());
    }
    RemoveDirectoryW(seg_dir.c_str());

    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.total_size = static_cast<uint64_t>(final_sz.QuadPart);
        item_.downloaded_size = item_.total_size;
        item_.current_speed_bps = 0.0;
        item_.status = DownloadStatus::Completed;
        item_.error_message.clear();
    }
    running_.store(false);
    notify();
}

} // namespace opendm
