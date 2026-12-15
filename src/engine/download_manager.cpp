#include "download_manager.h"
#include "../common/format.h"
#include "../common/utf8.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <ctime>

namespace opendm {

DownloadManager::DownloadManager(std::wstring data_dir)
    : data_dir_(data_dir.empty() ? get_default_data_dir_w() : std::move(data_dir)) {}

DownloadManager::~DownloadManager() {
    shutdown();
}

void DownloadManager::initialize() {
    std::lock_guard<std::mutex> lk(mu_);
    load_state_from_dir(data_dir_, state_);
    if (state_.queues.empty()) state_.queues = make_default_queues();
    if (state_.settings.global_speed_limit_enabled) {
        global_limiter_.set_limit_kbps(state_.settings.global_speed_limit_kbps);
    } else {
        global_limiter_.set_limit_kbps(0);
    }
    stop_sched_.store(false);
    sched_thread_ = std::thread(&DownloadManager::scheduler_loop, this);
}

void DownloadManager::shutdown() {
    stop_sched_.store(true);
    if (sched_thread_.joinable()) {
        sched_thread_.join();
    }

    std::map<uint64_t, ActiveRunner> to_stop;
    std::vector<ActiveRunner> old_retired;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& kv : active_) {
            if (kv.second.normal) kv.second.normal->request_stop(true);
            if (kv.second.hls) kv.second.hls->request_stop(true);
            if (kv.second.media) kv.second.media->request_stop(true);
        }
        to_stop = std::move(active_);
        old_retired = std::move(retired_);
    }

    for (auto& kv : to_stop) {
        if (kv.second.normal) kv.second.normal->wait();
        if (kv.second.hls) kv.second.hls->wait();
        if (kv.second.media) kv.second.media->wait();
    }
    for (auto& r : old_retired) {
        if (r.normal) r.normal->wait();
        if (r.hls) r.hls->wait();
        if (r.media) r.media->wait();
    }

    std::lock_guard<std::mutex> lk(mu_);
    save_locked();
}

void DownloadManager::set_callbacks(ItemEventCallback on_item_event, CompletionActionCallback on_completion_action) {
    std::lock_guard<std::mutex> lk(mu_);
    on_item_event_ = std::move(on_item_event);
    on_completion_action_ = std::move(on_completion_action);
}

DownloadItem* DownloadManager::find_item_locked(uint64_t id) {
    for (auto& d : state_.downloads) {
        if (d.id == id) return &d;
    }
    return nullptr;
}

const DownloadItem* DownloadManager::find_item_locked(uint64_t id) const {
    for (const auto& d : state_.downloads) {
        if (d.id == id) return &d;
    }
    return nullptr;
}

QueueConfig* DownloadManager::find_queue_locked(uint32_t qid) {
    for (auto& q : state_.queues) {
        if (q.id == qid) return &q;
    }
    return nullptr;
}

void DownloadManager::reap_retired_locked() {
    for (auto it = retired_.begin(); it != retired_.end();) {
        bool done = true;
        if (it->normal && it->normal->is_running()) done = false;
        if (it->hls && it->hls->is_running()) done = false;
        if (it->media && it->media->is_running()) done = false;
        if (done) {
            if (it->normal) it->normal->wait();
            if (it->hls) it->hls->wait();
            if (it->media) it->media->wait();
            it = retired_.erase(it);
        } else {
            ++it;
        }
    }
}

void DownloadManager::save_locked() {
    save_state_to_dir(data_dir_, state_);
}

void DownloadManager::save_now() {
    std::lock_guard<std::mutex> lk(mu_);
    save_locked();
}

uint64_t DownloadManager::add_download(const AddDownloadRequest& req) {
    ItemEventCallback cb;
    uint64_t new_id = 0;
    DownloadStatus st = DownloadStatus::Queued;
    {
        std::lock_guard<std::mutex> lk(mu_);
        reap_retired_locked();

        DownloadItem item;
        item.id = state_.next_download_id++;
        item.url = trim_ascii(req.url);
        item.referer = req.referer;
        item.cookies = req.cookies;
        item.user_agent = req.user_agent;
        item.auth_user = req.auth_user;
        item.auth_pass = req.auth_pass;
        if (item.auth_user.empty()) {
            if (const SiteLoginRule* rule = find_site_login(item.url, state_.settings.site_logins)) {
                item.auth_user = rule->username;
                item.auth_pass = rule->password;
            }
        }
        item.description = req.description;
        item.queue_id = req.queue_id ? req.queue_id : 1;
        item.max_connections = resolve_max_connections_for_url(item.url, state_.settings, req.max_connections);
        item.speed_limit_kbps = req.speed_limit_kbps;
        item.show_complete_dialog = state_.settings.show_complete_dialog;
        item.created_at = current_unix_timestamp();

        std::string raw_name = !req.filename.empty() ? sanitize_filename(req.filename) : extract_filename_from_url(item.url);
        item.custom_filename = !req.filename.empty();
        item.is_media_page = req.is_media_page || is_media_page_url(item.url);
        item.media_format = req.media_format;
        item.is_hls = !item.is_media_page && (req.is_hls || (get_file_extension_upper(raw_name) == "M3U8"));
        item.hls_variant_index = req.hls_variant_index;
        if (item.is_hls && get_file_extension_upper(raw_name) == "M3U8") {
            size_t dot = raw_name.rfind('.');
            raw_name = (dot == std::string::npos ? raw_name : raw_name.substr(0, dot)) + ".ts";
        }
        bool is_audio_preset = (ascii_lower(item.media_format) == "audio_mp3" || ascii_lower(item.media_format) == "audio_m4a");
        if (item.is_media_page) {
            std::string lo = ascii_lower(raw_name);
            if (lo == "watch" || lo == "video" || lo == "download" || get_file_extension_upper(raw_name).empty()) {
                raw_name += (ascii_lower(item.media_format) == "audio_mp3") ? ".mp3" : (is_audio_preset ? ".m4a" : ".mp4");
            }
        }

        item.category = !req.category.empty()
            ? req.category
            : (item.is_media_page ? (is_audio_preset ? "Music" : "Video")
                                  : guess_category_for_filename(raw_name, state_.settings.categories));
        item.save_dir = !req.save_dir.empty() ? req.save_dir
                                              : get_default_dir_for_category(item.category, state_.settings);
        if (item.save_dir.empty()) item.save_dir = state_.settings.default_save_dir;
        item.filename = ensure_unique_filepath(item.save_dir, raw_name);

        item.status = req.start_immediately ? DownloadStatus::Probing : DownloadStatus::Queued;
        new_id = item.id;

        if (QueueConfig* q = find_queue_locked(item.queue_id)) {
            q->item_ids.push_back(new_id);
        }
        state_.downloads.push_back(item);

        if (req.start_immediately) {
            DownloadItem* stored = find_item_locked(new_id);
            if (stored) launch_item_locked(*stored);
            st = DownloadStatus::Probing;
        } else {
            st = DownloadStatus::Queued;
        }
        save_locked();
        cb = on_item_event_;
    }
    if (cb) cb(new_id, st);
    return new_id;
}

void DownloadManager::launch_item_locked(DownloadItem& item) {
    if (active_.find(item.id) != active_.end()) return;
    item.status = DownloadStatus::Probing;
    item.error_message.clear();

    auto cb = [this](const DownloadItem& snap) { this->on_task_snapshot(snap); };
    ActiveRunner runner;
    if (item.is_media_page || is_media_page_url(item.url)) {
        item.is_media_page = true;
        runner.media = std::make_unique<MediaDownloader>(item, state_.settings, &global_limiter_, cb);
        runner.media->start();
    } else if (item.is_hls) {
        runner.hls = std::make_unique<HlsDownloader>(item, state_.settings, &global_limiter_, cb);
        runner.hls->start();
    } else {
        runner.normal = std::make_unique<DownloadTask>(item, state_.settings, &global_limiter_, cb);
        runner.normal->start();
    }
    active_[item.id] = std::move(runner);
}

void DownloadManager::on_task_snapshot(const DownloadItem& snap) {
    ItemEventCallback item_cb;
    CompletionActionCallback comp_cb;
    CompletionAction action_to_run = CompletionAction::None;
    bool status_changed = false;

    {
        std::lock_guard<std::mutex> lk(mu_);
        DownloadItem* dst = find_item_locked(snap.id);
        if (!dst) return;

        bool was_done = (dst->status == DownloadStatus::Completed);
        status_changed = (dst->status != snap.status);
        *dst = snap;

        bool terminal = (snap.status == DownloadStatus::Completed ||
                         snap.status == DownloadStatus::Paused ||
                         snap.status == DownloadStatus::Stopped ||
                         snap.status == DownloadStatus::Error);
        if (terminal) {
            auto it = active_.find(snap.id);
            if (it != active_.end()) {
                retired_.push_back(std::move(it->second));
                active_.erase(it);
            }
            save_locked();
            if (snap.status == DownloadStatus::Completed && !was_done) {
                action_to_run = snap.completion_action;
                comp_cb = on_completion_action_;
            }
        }
        item_cb = on_item_event_;
    }

    if (item_cb && status_changed) {
        item_cb(snap.id, snap.status);
    }
    if (comp_cb && snap.status == DownloadStatus::Completed) {
        comp_cb(action_to_run, snap.id);
    }
}

bool DownloadManager::start_download(uint64_t id) {
    ItemEventCallback cb;
    {
        std::lock_guard<std::mutex> lk(mu_);
        reap_retired_locked();
        DownloadItem* item = find_item_locked(id);
        if (!item) return false;
        if (item->status == DownloadStatus::Completed) return false;
        if (active_.find(id) != active_.end()) return true;
        launch_item_locked(*item);
        cb = on_item_event_;
    }
    if (cb) cb(id, DownloadStatus::Probing);
    return true;
}

bool DownloadManager::pause_download(uint64_t id, bool as_pause) {
    ActiveRunner runner;
    bool found = false;
    ItemEventCallback cb;
    DownloadStatus final_st = as_pause ? DownloadStatus::Paused : DownloadStatus::Stopped;
    bool notify_cb = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = active_.find(id);
        if (it != active_.end()) {
            if (it->second.normal) it->second.normal->request_stop(as_pause);
            if (it->second.hls) it->second.hls->request_stop(as_pause);
            if (it->second.media) it->second.media->request_stop(as_pause);
            runner = std::move(it->second);
            active_.erase(it);
            found = true;
        } else {
            if (DownloadItem* item = find_item_locked(id)) {
                if (item->status == DownloadStatus::Queued || item->status == DownloadStatus::Probing) {
                    item->status = final_st;
                    save_locked();
                    cb = on_item_event_;
                    notify_cb = true;
                }
            }
        }
    }
    if (notify_cb) {
        if (cb) cb(id, final_st);
        return true;
    }
    if (found) {
        if (runner.normal) runner.normal->wait();
        if (runner.hls) runner.hls->wait();
        if (runner.media) runner.media->wait();
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (DownloadItem* item = find_item_locked(id)) {
                if (item->status != DownloadStatus::Completed && item->status != DownloadStatus::Error) {
                    item->status = final_st;
                }
                final_st = item->status;
            }
            save_locked();
            cb = on_item_event_;
        }
        if (cb) cb(id, final_st);
        return true;
    }
    return false;
}

void DownloadManager::stop_all() {
    std::vector<uint64_t> ids;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (const auto& kv : active_) ids.push_back(kv.first);
        for (auto& q : state_.queues) q.running = false;
    }
    for (uint64_t id : ids) pause_download(id, true);
}

bool DownloadManager::delete_download(uint64_t id, bool delete_file_from_disk) {
    pause_download(id, false);
    std::lock_guard<std::mutex> lk(mu_);
    std::wstring final_p;
    std::wstring part_p;
    for (auto it = state_.downloads.begin(); it != state_.downloads.end(); ++it) {
        if (it->id == id) {
            std::wstring wdir = utf8_to_wide(it->save_dir);
            final_p = join_path_w(wdir, utf8_to_wide(it->filename));
            part_p = final_p + L".opendm.part";
            state_.downloads.erase(it);
            for (auto& q : state_.queues) {
                q.item_ids.erase(std::remove(q.item_ids.begin(), q.item_ids.end(), id), q.item_ids.end());
            }
            save_locked();
            if (!part_p.empty()) DeleteFileW(part_p.c_str());
            if (delete_file_from_disk && !final_p.empty()) DeleteFileW(final_p.c_str());
            return true;
        }
    }
    return false;
}

int DownloadManager::delete_completed() {
    std::lock_guard<std::mutex> lk(mu_);
    int removed = 0;
    for (auto it = state_.downloads.begin(); it != state_.downloads.end();) {
        if (it->status == DownloadStatus::Completed) {
            uint64_t id = it->id;
            it = state_.downloads.erase(it);
            for (auto& q : state_.queues) {
                q.item_ids.erase(std::remove(q.item_ids.begin(), q.item_ids.end(), id), q.item_ids.end());
            }
            ++removed;
        } else {
            ++it;
        }
    }
    if (removed > 0) save_locked();
    return removed;
}

bool DownloadManager::refresh_download_address(uint64_t id, const std::string& new_url,
                                               const std::string& new_referer, const std::string& new_cookies) {
    pause_download(id, true);
    std::lock_guard<std::mutex> lk(mu_);
    DownloadItem* item = find_item_locked(id);
    if (!item || !is_http_url(new_url)) return false;
    item->url = trim_ascii(new_url);
    item->final_url.clear();
    if (!new_referer.empty()) item->referer = new_referer;
    if (!new_cookies.empty()) item->cookies = new_cookies;
    item->error_message.clear();
    if (item->status == DownloadStatus::Error) item->status = DownloadStatus::Paused;
    save_locked();
    return true;
}

bool DownloadManager::move_to_queue(uint64_t id, uint32_t queue_id) {
    std::lock_guard<std::mutex> lk(mu_);
    DownloadItem* item = find_item_locked(id);
    QueueConfig* target = find_queue_locked(queue_id);
    if (!item || !target) return false;
    for (auto& q : state_.queues) {
        q.item_ids.erase(std::remove(q.item_ids.begin(), q.item_ids.end(), id), q.item_ids.end());
    }
    item->queue_id = queue_id;
    target->item_ids.push_back(id);
    save_locked();
    return true;
}

bool DownloadManager::set_item_speed_limit(uint64_t id, uint64_t kbps) {
    std::lock_guard<std::mutex> lk(mu_);
    DownloadItem* item = find_item_locked(id);
    if (!item) return false;
    item->speed_limit_kbps = kbps;
    auto it = active_.find(id);
    if (it != active_.end()) {
        if (it->second.normal) it->second.normal->set_item_speed_limit_kbps(kbps);
        if (it->second.hls) it->second.hls->set_item_speed_limit_kbps(kbps);
        if (it->second.media) it->second.media->set_item_speed_limit_kbps(kbps);
    }
    save_locked();
    return true;
}

bool DownloadManager::set_item_completion_options(uint64_t id, CompletionAction action, bool show_dialog) {
    std::lock_guard<std::mutex> lk(mu_);
    DownloadItem* item = find_item_locked(id);
    if (!item) return false;
    item->completion_action = action;
    item->show_complete_dialog = show_dialog;
    save_locked();
    return true;
}

std::vector<QueueConfig> DownloadManager::get_queues() const {
    std::lock_guard<std::mutex> lk(mu_);
    return state_.queues;
}

bool DownloadManager::get_queue(uint32_t queue_id, QueueConfig& out) const {
    std::lock_guard<std::mutex> lk(mu_);
    for (const auto& q : state_.queues) {
        if (q.id == queue_id) {
            out = q;
            return true;
        }
    }
    return false;
}

uint32_t DownloadManager::create_queue(const std::string& name) {
    std::lock_guard<std::mutex> lk(mu_);
    QueueConfig q;
    q.id = state_.next_queue_id++;
    q.name = name.empty() ? ("Queue " + std::to_string(q.id)) : name;
    state_.queues.push_back(q);
    save_locked();
    return q.id;
}

bool DownloadManager::delete_queue(uint32_t queue_id) {
    if (queue_id <= 2) return false; // Keep Main & Sync queues
    std::lock_guard<std::mutex> lk(mu_);
    for (auto it = state_.queues.begin(); it != state_.queues.end(); ++it) {
        if (it->id == queue_id) {
            for (auto& d : state_.downloads) {
                if (d.queue_id == queue_id) d.queue_id = 1;
            }
            state_.queues.erase(it);
            save_locked();
            return true;
        }
    }
    return false;
}

bool DownloadManager::update_queue(const QueueConfig& cfg) {
    std::lock_guard<std::mutex> lk(mu_);
    QueueConfig* q = find_queue_locked(cfg.id);
    if (!q) return false;
    bool was_running = q->running;
    *q = cfg;
    q->running = was_running;
    if (q->max_concurrent < 1) q->max_concurrent = 1;
    save_locked();
    return true;
}

void DownloadManager::start_queue(uint32_t queue_id) {
    std::lock_guard<std::mutex> lk(mu_);
    if (QueueConfig* q = find_queue_locked(queue_id)) {
        q->running = true;
    }
}

void DownloadManager::stop_queue(uint32_t queue_id) {
    std::vector<uint64_t> to_pause;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (QueueConfig* q = find_queue_locked(queue_id)) {
            q->running = false;
        }
        for (const auto& d : state_.downloads) {
            if (d.queue_id == queue_id && active_.find(d.id) != active_.end()) {
                to_pause.push_back(d.id);
            }
        }
    }
    for (uint64_t id : to_pause) pause_download(id, true);
}

bool DownloadManager::move_queue_item(uint32_t queue_id, uint64_t item_id, int delta) {
    std::lock_guard<std::mutex> lk(mu_);
    QueueConfig* q = find_queue_locked(queue_id);
    if (!q) return false;
    auto it = std::find(q->item_ids.begin(), q->item_ids.end(), item_id);
    if (it == q->item_ids.end()) return false;
    size_t idx = static_cast<size_t>(it - q->item_ids.begin());
    if (delta < 0 && idx > 0) {
        std::swap(q->item_ids[idx], q->item_ids[idx - 1]);
        save_locked();
        return true;
    }
    if (delta > 0 && idx + 1 < q->item_ids.size()) {
        std::swap(q->item_ids[idx], q->item_ids[idx + 1]);
        save_locked();
        return true;
    }
    return false;
}

AppSettings DownloadManager::get_settings() const {
    std::lock_guard<std::mutex> lk(mu_);
    return state_.settings;
}

void DownloadManager::update_settings(const AppSettings& s) {
    std::lock_guard<std::mutex> lk(mu_);
    state_.settings = s;
    global_limiter_.set_limit_kbps(s.global_speed_limit_enabled ? s.global_speed_limit_kbps : 0);
    for (auto& kv : active_) {
        if (kv.second.normal) kv.second.normal->update_settings(s);
        if (kv.second.hls) kv.second.hls->update_settings(s);
        if (kv.second.media) kv.second.media->update_settings(s);
    }
    save_locked();
}

void DownloadManager::set_global_speed_limit(bool enabled, uint64_t kbps) {
    std::lock_guard<std::mutex> lk(mu_);
    state_.settings.global_speed_limit_enabled = enabled;
    state_.settings.global_speed_limit_kbps = kbps;
    global_limiter_.set_limit_kbps(enabled ? kbps : 0);
    save_locked();
}

std::vector<DownloadItem> DownloadManager::get_all_downloads() const {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<DownloadItem> out = state_.downloads;
    for (auto& d : out) {
        auto it = active_.find(d.id);
        if (it != active_.end()) {
            if (it->second.normal) d = it->second.normal->snapshot();
            else if (it->second.hls) d = it->second.hls->snapshot();
            else if (it->second.media) d = it->second.media->snapshot();
        }
    }
    return out;
}

bool DownloadManager::get_download(uint64_t id, DownloadItem& out) const {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = active_.find(id);
    if (it != active_.end()) {
        if (it->second.normal) { out = it->second.normal->snapshot(); return true; }
        if (it->second.hls) { out = it->second.hls->snapshot(); return true; }
        if (it->second.media) { out = it->second.media->snapshot(); return true; }
    }
    const DownloadItem* p = find_item_locked(id);
    if (!p) return false;
    out = *p;
    return true;
}

bool DownloadManager::find_duplicate_by_url(const std::string& url, DownloadItem& out) const {
    std::string target = trim_ascii(url);
    if (target.empty()) return false;
    std::lock_guard<std::mutex> lk(mu_);
    for (auto it = state_.downloads.rbegin(); it != state_.downloads.rend(); ++it) {
        if (trim_ascii(it->url) == target || (!it->final_url.empty() && trim_ascii(it->final_url) == target)) {
            out = *it;
            auto act_it = active_.find(it->id);
            if (act_it != active_.end()) {
                if (act_it->second.normal) out = act_it->second.normal->snapshot();
                else if (act_it->second.hls) out = act_it->second.hls->snapshot();
                else if (act_it->second.media) out = act_it->second.media->snapshot();
            }
            return true;
        }
    }
    return false;
}

bool DownloadManager::find_duplicate_request(const AddDownloadRequest& req, DownloadItem& out) const {
    std::string target = trim_ascii(req.url);
    if (target.empty()) return false;

    auto norm_media_fmt = [](const std::string& fmt) {
        std::string lo = ascii_lower(trim_ascii(fmt));
        return lo.empty() ? std::string("best") : lo;
    };
    bool req_is_media = req.is_media_page || is_media_page_url(target);
    std::string req_fmt = norm_media_fmt(req.media_format);

    std::lock_guard<std::mutex> lk(mu_);
    for (auto it = state_.downloads.rbegin(); it != state_.downloads.rend(); ++it) {
        bool url_match = (trim_ascii(it->url) == target) ||
                         (!it->final_url.empty() && trim_ascii(it->final_url) == target);
        if (!url_match) continue;

        if (req_is_media || it->is_media_page) {
            if (norm_media_fmt(it->media_format) != req_fmt) {
                continue;
            }
        } else if (req.is_hls || it->is_hls) {
            if (it->hls_variant_index != req.hls_variant_index) {
                continue;
            }
        }

        out = *it;
        auto act_it = active_.find(it->id);
        if (act_it != active_.end()) {
            if (act_it->second.normal) out = act_it->second.normal->snapshot();
            else if (act_it->second.hls) out = act_it->second.hls->snapshot();
            else if (act_it->second.media) out = act_it->second.media->snapshot();
        }
        return true;
    }
    return false;
}

double DownloadManager::total_active_speed_bps() const {
    std::lock_guard<std::mutex> lk(mu_);
    double sum = 0.0;
    for (const auto& kv : active_) {
        if (kv.second.normal) sum += kv.second.normal->snapshot().current_speed_bps;
        else if (kv.second.hls) sum += kv.second.hls->snapshot().current_speed_bps;
        else if (kv.second.media) sum += kv.second.media->snapshot().current_speed_bps;
    }
    return sum;
}

int DownloadManager::active_download_count() const {
    std::lock_guard<std::mutex> lk(mu_);
    return static_cast<int>(active_.size());
}

void DownloadManager::scheduler_loop() {
    while (!stop_sched_.load()) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        if (stop_sched_.load()) break;

        std::time_t now_t = std::time(nullptr);
        std::tm local_tm{};
        localtime_s(&local_tm, &now_t);
        int cur_min_of_day = local_tm.tm_hour * 60 + local_tm.tm_min;

        std::vector<uint64_t> to_pause;
        CompletionAction queue_done_action = CompletionAction::None;
        CompletionActionCallback comp_cb;

        {
            std::lock_guard<std::mutex> lk(mu_);
            reap_retired_locked();

            for (auto& q : state_.queues) {
                if (q.schedule_enabled && cur_min_of_day != last_minute_checked_) {
                    int start_m = q.start_hour * 60 + q.start_minute;
                    int stop_m = q.stop_hour * 60 + q.stop_minute;
                    if (cur_min_of_day == start_m) q.running = true;
                    if (q.stop_enabled && cur_min_of_day == stop_m) {
                        q.running = false;
                        for (const auto& d : state_.downloads) {
                            if (d.queue_id == q.id && active_.find(d.id) != active_.end()) {
                                to_pause.push_back(d.id);
                            }
                        }
                    }
                }

                if (!q.running) continue;

                int active_in_q = 0;
                for (const auto& d : state_.downloads) {
                    if (d.queue_id == q.id && active_.find(d.id) != active_.end()) {
                        ++active_in_q;
                    }
                }

                bool any_pending = false;
                // Follow queue item_ids order first, then any unindexed queue members
                std::vector<uint64_t> ordered_ids = q.item_ids;
                for (const auto& d : state_.downloads) {
                    if (d.queue_id == q.id &&
                        std::find(ordered_ids.begin(), ordered_ids.end(), d.id) == ordered_ids.end()) {
                        ordered_ids.push_back(d.id);
                    }
                }

                for (uint64_t id : ordered_ids) {
                    DownloadItem* item = find_item_locked(id);
                    if (!item || item->queue_id != q.id) continue;
                    if (item->status == DownloadStatus::Queued || item->status == DownloadStatus::Paused) {
                        any_pending = true;
                        if (active_in_q < q.max_concurrent && active_.find(id) == active_.end()) {
                            launch_item_locked(*item);
                            ++active_in_q;
                        }
                    }
                }

                if (!any_pending && active_in_q == 0) {
                    q.running = false;
                    if (q.on_complete_action != CompletionAction::None) {
                        queue_done_action = q.on_complete_action;
                        comp_cb = on_completion_action_;
                    }
                }
            }
            last_minute_checked_ = cur_min_of_day;
        }

        for (uint64_t id : to_pause) pause_download(id, true);
        if (comp_cb && queue_done_action != CompletionAction::None) {
            comp_cb(queue_done_action, 0);
        }
    }
}

bool run_antivirus_scan_async(const AppSettings& settings, const std::wstring& full_file_path) {
    std::string exe_utf8 = trim_ascii(settings.antivirus_path);
    if (exe_utf8.empty() || full_file_path.empty()) return false;

    std::wstring exe_w = utf8_to_wide(exe_utf8);
    if (GetFileAttributesW(exe_w.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }

    std::string args_tmpl = trim_ascii(settings.antivirus_args);
    std::string file_utf8 = wide_to_utf8(full_file_path);
    std::string args_utf8;
    if (args_tmpl.empty()) {
        args_utf8 = "\"" + file_utf8 + "\"";
    } else {
        size_t pos = args_tmpl.find("%f");
        if (pos == std::string::npos) {
            args_utf8 = args_tmpl + " \"" + file_utf8 + "\"";
        } else {
            args_utf8 = args_tmpl;
            while ((pos = args_utf8.find("%f")) != std::string::npos) {
                args_utf8.replace(pos, 2, file_utf8);
            }
        }
    }

    std::wstring cmd = L"\"" + exe_w + L"\" " + utf8_to_wide(args_utf8);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe_w.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

} // namespace opendm
