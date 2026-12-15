#pragma once

#include "../common/storage.h"
#include "../common/types.h"
#include "download_task.h"
#include "hls_downloader.h"
#include "media_downloader.h"
#include "rate_limiter.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace opendm {

struct AddDownloadRequest {
    std::string url;
    std::string filename;
    std::string save_dir;
    std::string category;
    uint32_t queue_id = 1;
    std::string description;
    std::string referer;
    std::string cookies;
    std::string user_agent;
    std::string auth_user;
    std::string auth_pass;
    int max_connections = 0; // 0 = use settings default
    uint64_t speed_limit_kbps = 0;
    bool start_immediately = true;
    bool is_hls = false;
    int hls_variant_index = -1;
    bool is_media_page = false;
    std::string media_format;
};

class DownloadManager {
public:
    using ItemEventCallback = std::function<void(uint64_t id, DownloadStatus new_status)>;
    using CompletionActionCallback = std::function<void(CompletionAction action, uint64_t item_id)>;

    explicit DownloadManager(std::wstring data_dir = L"");
    ~DownloadManager();

    DownloadManager(const DownloadManager&) = delete;
    DownloadManager& operator=(const DownloadManager&) = delete;

    void initialize();
    void shutdown();

    void set_callbacks(ItemEventCallback on_item_event, CompletionActionCallback on_completion_action);

    uint64_t add_download(const AddDownloadRequest& req);
    bool start_download(uint64_t id);
    bool pause_download(uint64_t id, bool as_pause = true);
    void stop_all();
    bool delete_download(uint64_t id, bool delete_file_from_disk);
    int delete_completed();

    bool refresh_download_address(uint64_t id, const std::string& new_url,
                                  const std::string& new_referer = "",
                                  const std::string& new_cookies = "");
    bool move_to_queue(uint64_t id, uint32_t queue_id);
    bool set_item_speed_limit(uint64_t id, uint64_t kbps);
    bool set_item_completion_options(uint64_t id, CompletionAction action, bool show_dialog);

    // Queue management
    std::vector<QueueConfig> get_queues() const;
    bool get_queue(uint32_t queue_id, QueueConfig& out) const;
    uint32_t create_queue(const std::string& name);
    bool delete_queue(uint32_t queue_id);
    bool update_queue(const QueueConfig& cfg);
    void start_queue(uint32_t queue_id);
    void stop_queue(uint32_t queue_id);
    bool move_queue_item(uint32_t queue_id, uint64_t item_id, int delta);

    // Settings
    AppSettings get_settings() const;
    void update_settings(const AppSettings& s);
    void set_global_speed_limit(bool enabled, uint64_t kbps);

    // Queries
    std::vector<DownloadItem> get_all_downloads() const;
    bool get_download(uint64_t id, DownloadItem& out) const;
    bool find_duplicate_by_url(const std::string& url, DownloadItem& out) const;
    bool find_duplicate_request(const AddDownloadRequest& req, DownloadItem& out) const;
    double total_active_speed_bps() const;
    int active_download_count() const;

    void save_now();

private:
    struct ActiveRunner {
        std::unique_ptr<DownloadTask> normal;
        std::unique_ptr<HlsDownloader> hls;
        std::unique_ptr<MediaDownloader> media;
    };

    mutable std::mutex mu_;
    std::wstring data_dir_;
    PersistedState state_;
    RateLimiter global_limiter_;
    std::map<uint64_t, ActiveRunner> active_;
    std::vector<ActiveRunner> retired_;

    ItemEventCallback on_item_event_;
    CompletionActionCallback on_completion_action_;

    std::atomic<bool> stop_sched_{false};
    std::thread sched_thread_;
    int last_minute_checked_ = -1;

    void scheduler_loop();
    void on_task_snapshot(const DownloadItem& snap);
    void launch_item_locked(DownloadItem& item);
    void reap_retired_locked();
    void save_locked();
    DownloadItem* find_item_locked(uint64_t id);
    const DownloadItem* find_item_locked(uint64_t id) const;
    QueueConfig* find_queue_locked(uint32_t qid);
};

// Launches configured external antivirus scanner asynchronously for a completed file.
bool run_antivirus_scan_async(const AppSettings& settings, const std::wstring& full_file_path);

} // namespace opendm
