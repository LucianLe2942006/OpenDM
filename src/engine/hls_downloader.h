#pragma once

#include "../common/types.h"
#include "http_client.h"
#include "rate_limiter.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace opendm {

struct HlsVariant {
    uint64_t bandwidth = 0;
    std::string resolution;
    std::string url;
};

struct HlsSegment {
    size_t index = 0;
    uint64_t media_sequence = 0;
    double duration_sec = 0.0;
    std::string url;
    bool encrypted = false;
    std::string key_url;
    bool has_explicit_iv = false;
    uint8_t iv[16]{};
};

struct HlsPlaylist {
    bool is_master = false;
    std::vector<HlsVariant> variants;
    uint64_t media_sequence_base = 0;
    std::string init_map_url;
    std::vector<HlsSegment> segments;
};

bool parse_m3u8_playlist(const std::string& content, const std::string& base_url, HlsPlaylist& out);

class HlsDownloader {
public:
    using UpdateCallback = std::function<void(const DownloadItem& snapshot)>;

    HlsDownloader(DownloadItem initial_item, AppSettings settings,
                  RateLimiter* global_limiter, UpdateCallback on_update);
    ~HlsDownloader();

    HlsDownloader(const HlsDownloader&) = delete;
    HlsDownloader& operator=(const HlsDownloader&) = delete;

    void start();
    void request_stop(bool as_pause);
    void wait();
    void set_item_speed_limit_kbps(uint64_t kbps);
    void update_settings(const AppSettings& settings);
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
    std::thread runner_;

    void run();
    void notify();
};

} // namespace opendm
