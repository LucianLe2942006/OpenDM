#pragma once

#include "../common/types.h"
#include "download_task.h"
#include "http_client.h"
#include "rate_limiter.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace opendm {

// Returns true for streaming video/audio web pages (YouTube, TikTok, Facebook, Instagram, X, etc.)
// that require extractor + muxer resolution rather than raw HTML HTTP download.
bool is_media_page_url(const std::string& url);

// Builds yt-dlp -f selector for a given format preset ("best", "1080p", "720p", "480p", "360p", "audio_m4a", "audio_mp3").
std::string build_ytdlp_format_selector(const std::string& media_format, bool has_ffmpeg);

// Parses OPENDM_PROG|downloaded|total|estimate|speed|eta lines emitted by yt-dlp --progress-template.
bool parse_ytdlp_progress_line(const std::string& line,
                               uint64_t& dl_bytes,
                               uint64_t& total_bytes,
                               double& speed_bps,
                               int64_t& eta_sec);

struct ResolvedMediaStream {
    std::string url;
    std::string ext;
    std::string protocol;
    uint64_t filesize = 0;
    uint64_t http_chunk_size = 0;
    std::string user_agent;
    std::string referer;
    std::string cookies;
};

struct ResolvedMediaInfo {
    bool ok = false;
    bool can_multiconn = false;
    std::string title;
    std::vector<ResolvedMediaStream> streams; // 1 (combined/audio) or 2 (video + audio)
};

// Parses yt-dlp --dump-single-json output and determines direct multi-connection eligibility.
ResolvedMediaInfo parse_ytdlp_stream_json(const std::string& json_text,
                                          bool has_ffmpeg,
                                          const std::string& media_format);

class MediaDownloader {
public:
    using UpdateCallback = std::function<void(const DownloadItem& snapshot)>;

    MediaDownloader(DownloadItem initial_item, AppSettings settings,
                    RateLimiter* global_limiter, UpdateCallback on_update);
    ~MediaDownloader();

    MediaDownloader(const MediaDownloader&) = delete;
    MediaDownloader& operator=(const MediaDownloader&) = delete;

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

    std::mutex proc_mu_;
    HANDLE active_proc_ = nullptr;
    HANDLE active_job_ = nullptr;
    HttpStream* active_stream_ = nullptr;
    DownloadTask* active_task_ = nullptr;

    void run();
    bool run_capture_process(const std::wstring& cmd, const std::wstring& work_dir,
                             bool merge_stderr, std::string& out_stdout, DWORD& out_exit);
    bool run_multiconn_download(const DownloadItem& snap_item, const AppSettings& snap_settings,
                                const std::wstring& ytdlp_exe, const std::wstring& ffmpeg_dir,
                                const std::wstring& deno_exe, bool& out_should_fallback);
    void run_ytdlp_fallback(const DownloadItem& snap_item, const AppSettings& snap_settings,
                            const std::wstring& ytdlp_exe, const std::wstring& ffmpeg_dir,
                            const std::wstring& deno_exe);
    bool download_tool_file(const std::string& url, const std::wstring& dest_path,
                            const std::string& status_label, std::string& err);
    bool ensure_ytdlp_exe(std::wstring& out_path, std::string& err);
    std::wstring ensure_ffmpeg_dir();
    std::wstring ensure_deno_exe();
    void terminate_active();
    void notify();
};

} // namespace opendm
