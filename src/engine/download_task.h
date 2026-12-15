#pragma once

#include "../common/types.h"
#include "http_client.h"
#include "rate_limiter.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace opendm {

class DownloadTask {
public:
    using UpdateCallback = std::function<void(const DownloadItem& snapshot)>;

    DownloadTask(DownloadItem initial_item, AppSettings settings,
                 RateLimiter* global_limiter, UpdateCallback on_update);
    ~DownloadTask();

    DownloadTask(const DownloadTask&) = delete;
    DownloadTask& operator=(const DownloadTask&) = delete;

    void start();
    void request_stop(bool as_pause);
    void wait();

    void set_item_speed_limit_kbps(uint64_t kbps);
    void update_settings(const AppSettings& settings);
    void set_max_range_chunk_bytes(uint64_t bytes) { max_range_chunk_bytes_.store(bytes); }
    void set_send_if_range(bool enable) { send_if_range_.store(enable); }
    DownloadItem snapshot() const;
    bool is_running() const { return running_.load(); }

private:
    mutable std::mutex mu_;
    DownloadItem item_;
    AppSettings settings_;
    RateLimiter* global_limiter_;
    RateLimiter item_limiter_;
    UpdateCallback on_update_;

    std::atomic<bool> stop_flag_{false};
    std::atomic<bool> pause_requested_{true};
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> max_range_chunk_bytes_{0};
    std::atomic<bool> send_if_range_{true};
    std::thread runner_;

    std::mutex streams_mu_;
    std::vector<HttpStream*> active_streams_;

    void run();
    bool prepare_part_file(const std::wstring& part_path, uint64_t total_size, std::string& err);
    void init_segments_locked();
    void worker_loop(size_t seg_idx, const std::wstring& part_path,
                     const std::string& effective_url, const HttpRequestOptions& base_opts);
    void register_stream(HttpStream* s);
    void unregister_stream(HttpStream* s);
    void abort_all_streams();
    void notify();
};

} // namespace opendm
