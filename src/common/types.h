#pragma once

#include "version.h"
#include <cstdint>
#include <string>
#include <vector>

namespace opendm {

enum class DownloadStatus : int {
    Queued = 0,
    Probing = 1,
    Downloading = 2,
    Paused = 3,
    Completed = 4,
    Error = 5,
    Stopped = 6
};

enum class CompletionAction : int {
    None = 0,
    OpenFile = 1,
    ExitApp = 2,
    SleepPC = 3,
    ShutdownPC = 4
};

enum class ProxyMode : int {
    System = 0,
    None = 1,
    Manual = 2
};

enum class ThemeMode : int {
    Light = 0,
    Dark = 1,
    System = 2
};

enum class HashAlgo : int {
    MD5 = 0,
    SHA1 = 1,
    SHA256 = 2
};

enum class DuplicatePolicy : int {
    Ask = 0,
    AutoRename = 1,
    Overwrite = 2,
    ResumeExisting = 3
};

struct SiteLoginRule {
    std::string host_pattern;
    std::string username;
    std::string password;
};

struct HostConnectionRule {
    std::string host_pattern;
    int max_connections = 4;
};

struct SegmentState {
    uint32_t id = 0;
    uint64_t start = 0;
    uint64_t end = 0;        // inclusive byte offset; UINT64_MAX if unknown/streaming
    uint64_t downloaded = 0;
    std::string status_text;
    double speed_bps = 0.0;  // live runtime metric (not persisted)
};

struct DownloadItem {
    uint64_t id = 0;
    std::string url;
    std::string final_url;
    std::string filename;
    std::string save_dir;
    std::string category = "General";
    uint32_t queue_id = 1; // 1 = Main Download Queue, 2 = Synchronization Queue
    std::string description;
    std::string referer;
    std::string cookies;
    std::string user_agent;
    std::string auth_user;
    std::string auth_pass;
    std::string etag;
    std::string last_modified;
    uint64_t total_size = 0;
    uint64_t downloaded_size = 0;
    bool resumable = false;
    bool is_hls = false;
    bool is_media_page = false;
    std::string media_format; // "best", "1080p", "720p", "480p", "360p", "audio_m4a", "audio_mp3"
    bool custom_filename = false;
    int hls_variant_index = -1; // -1 = highest bandwidth
    DownloadStatus status = DownloadStatus::Paused;
    std::string error_message;
    int max_connections = 8;
    uint64_t speed_limit_kbps = 0; // 0 = unlimited
    CompletionAction completion_action = CompletionAction::None;
    bool show_complete_dialog = true;
    int64_t created_at = 0;
    int64_t last_try_at = 0;
    std::vector<SegmentState> segments;

    // Live runtime metrics (not persisted)
    double current_speed_bps = 0.0;
    int64_t eta_seconds = -1;
};

struct QueueConfig {
    uint32_t id = 1;
    std::string name;
    int max_concurrent = 4;
    bool schedule_enabled = false;
    int start_hour = 0;
    int start_minute = 0;
    bool stop_enabled = false;
    int stop_hour = 6;
    int stop_minute = 0;
    CompletionAction on_complete_action = CompletionAction::None;
    bool running = false;
    std::vector<uint64_t> item_ids;
};

struct CategoryRule {
    std::string name;
    std::string extensions; // space-separated uppercase extensions, e.g. "ZIP RAR 7Z"
    std::string default_dir;
};

struct AppSettings {
    bool launch_at_startup = false;
    bool start_minimized = false;
    bool minimize_to_tray = true;
    bool clipboard_monitor = true;
    bool show_drop_target = false;
    bool show_complete_dialog = true;
    bool sound_enabled = true;
    bool portable_mode = false;
    bool remember_speed_limit = false;

    int default_connections = 8;     // 1..32
    int connect_timeout_sec = 20;
    int max_retries = 5;
    int retry_delay_sec = 3;

    bool global_speed_limit_enabled = false;
    uint64_t global_speed_limit_kbps = 0;

    ProxyMode proxy_mode = ProxyMode::System;
    std::string proxy_host;
    int proxy_port = 8080;
    std::string proxy_user;
    std::string proxy_pass;
    std::string proxy_bypass;

    std::string default_save_dir;
    std::string temp_dir;
    std::string user_agent = "OpenDM/" OPENDM_VERSION_STR " (Windows; CleanRoom)";
    std::string excluded_sites;
    std::string intercepted_extensions =
        "3GP 7Z AAC ACE AIF ARJ ASF AVI BIN BZ2 DEB DMG DOC DOCX EXE FLAC FLV GZ IMG ISO LZH "
        "M4A M4V MKV MOV MP3 MP4 MPA MPE MPEG MPG MSI MSU OGG OGV PDF PPT PPTX QT R0* R1* "
        "RAR RM RMVB RPM SEA SIT SITX TAR TIF TIFF WAV WEBM WMA WMV XLS XLSX XZ Z ZIP";

    std::string language = "en"; // "en" or "vi"
    ThemeMode theme_mode = ThemeMode::System;
    bool liquid_glass = false;

    DuplicatePolicy duplicate_policy = DuplicatePolicy::Ask;
    std::string antivirus_path;
    std::string antivirus_args = "\"%f\"";
    std::vector<SiteLoginRule> site_logins;
    std::vector<HostConnectionRule> host_connection_rules;

    std::vector<CategoryRule> categories;
};

struct ProbeResult {
    bool ok = false;
    int status_code = 0;
    std::string error_message;
    std::string final_url;
    std::string suggested_filename;
    std::string content_type;
    std::string etag;
    std::string last_modified;
    uint64_t total_size = 0;
    bool resumable = false;
    bool is_hls = false;
    bool is_media_page = false;
    std::string media_format; // "best", "1080p", "720p", "480p", "360p", "audio_m4a", "audio_mp3"
    bool custom_filename = false;
};

inline const char* status_to_string(DownloadStatus s) {
    switch (s) {
        case DownloadStatus::Queued:      return "Queued";
        case DownloadStatus::Probing:     return "Connecting...";
        case DownloadStatus::Downloading: return "Downloading";
        case DownloadStatus::Paused:      return "Paused";
        case DownloadStatus::Completed:   return "Complete";
        case DownloadStatus::Error:       return "Error";
        case DownloadStatus::Stopped:     return "Stopped";
    }
    return "Unknown";
}

} // namespace opendm
