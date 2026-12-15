#include "media_downloader.h"
#include "../common/format.h"
#include "../common/json.h"
#include "../common/storage.h"
#include "../common/utf8.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <vector>

namespace opendm {

namespace {

bool contains_ci(const std::string& hay, const char* needle) {
    return ascii_lower(hay).find(needle) != std::string::npos;
}

bool host_matches(const std::string& host, const char* domain) {
    if (host == domain) return true;
    size_t dlen = std::strlen(domain);
    return host.size() > dlen &&
           host[host.size() - dlen - 1] == '.' &&
           host.compare(host.size() - dlen, dlen, domain) == 0;
}

std::string quote_cmd_arg_utf8(const std::string& s) {
    std::wstring ws = utf8_to_wide(s);
    std::wstring out = L"\"";
    unsigned bs = 0;
    for (wchar_t c : ws) {
        if (c == L'\\') {
            ++bs;
        } else if (c == L'"') {
            out.append(bs * 2 + 1, L'\\');
            out.push_back(L'"');
            bs = 0;
        } else {
            out.append(bs, L'\\');
            out.push_back(c);
            bs = 0;
        }
    }
    out.append(bs * 2, L'\\');
    out.push_back(L'"');
    return wide_to_utf8(out);
}

std::wstring quote_cmd_arg_w(const std::wstring& ws) {
    std::wstring out = L"\"";
    unsigned bs = 0;
    for (wchar_t c : ws) {
        if (c == L'\\') {
            ++bs;
        } else if (c == L'"') {
            out.append(bs * 2 + 1, L'\\');
            out.push_back(L'"');
            bs = 0;
        } else {
            out.append(bs, L'\\');
            out.push_back(c);
            bs = 0;
        }
    }
    out.append(bs * 2, L'\\');
    out.push_back(L'"');
    return out;
}

bool file_exists_nonempty_w(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return false;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    uint64_t sz = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
    return sz > 0;
}

uint64_t get_file_size_w(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return 0;
    return (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
}

std::wstring get_tools_dir_w() {
    wchar_t appdata[MAX_PATH * 2]{};
    if (GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH * 2) > 0) {
        std::wstring dir = join_path_w(join_path_w(appdata, L"OpenDM"), L"tools");
        ensure_directory_exists_w(dir);
        return dir;
    }
    std::wstring dir = join_path_w(get_exe_dir_w(), L"tools");
    ensure_directory_exists_w(dir);
    return dir;
}

std::wstring search_in_path_w(const wchar_t* exe_name) {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = SearchPathW(nullptr, exe_name, nullptr, MAX_PATH * 2, buf, nullptr);
    if (n > 0 && n < MAX_PATH * 2 && file_exists_nonempty_w(std::wstring(buf, n))) {
        return std::wstring(buf, n);
    }
    return L"";
}

bool is_windows_64bit() {
#ifdef _WIN64
    return true;
#else
    BOOL wow64 = FALSE;
    using FnIsWow64 = BOOL(WINAPI*)(HANDLE, PBOOL);
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    auto fn = k32 ? reinterpret_cast<FnIsWow64>(reinterpret_cast<void*>(GetProcAddress(k32, "IsWow64Process"))) : nullptr;
    if (fn && fn(GetCurrentProcess(), &wow64)) return wow64 != FALSE;
    return false;
#endif
}

std::string strip_known_ext(const std::string& filename) {
    size_t dot = filename.rfind('.');
    if (dot == std::string::npos || dot == 0) return filename;
    std::string ext = ascii_upper(filename.substr(dot + 1));
    if (ext == "MP4" || ext == "MKV" || ext == "WEBM" || ext == "M4A" ||
        ext == "MP3" || ext == "TS" || ext == "FLV" || ext == "MOV" || ext == "M3U8") {
        return filename.substr(0, dot);
    }
    return filename;
}

bool is_generic_stem(const std::string& stem) {
    std::string lo = ascii_lower(trim_ascii(stem));
    return lo.empty() || lo == "watch" || lo == "video" || lo == "media" ||
           lo == "download" || lo == "opendm_media" || lo == "index";
}

std::string escape_ytdlp_template_literal(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '%') out += "%%";
        else out.push_back(c);
    }
    return out;
}

uint64_t parse_u64_safe(const std::string& s) {
    std::string t = trim_ascii(s);
    if (t.empty() || t == "NA" || t == "None" || t == "nan") return 0;
    double d = std::atof(t.c_str());
    return (d > 0.0) ? static_cast<uint64_t>(d) : 0;
}

double parse_double_safe(const std::string& s) {
    std::string t = trim_ascii(s);
    if (t.empty() || t == "NA" || t == "None" || t == "nan") return 0.0;
    double d = std::atof(t.c_str());
    return (d > 0.0) ? d : 0.0;
}

int64_t parse_eta_safe(const std::string& s) {
    std::string t = trim_ascii(s);
    if (t.empty() || t == "NA" || t == "None" || t == "nan") return -1;
    double d = std::atof(t.c_str());
    return (d >= 0.0) ? static_cast<int64_t>(d) : -1;
}

std::string truncate_utf8_bytes(const std::string& s, size_t max_bytes) {
    if (s.size() <= max_bytes) return s;
    size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) {
        --cut;
    }
    return s.substr(0, cut);
}

void append_ytdlp_network_args(std::wstring& cmd, const DownloadItem& snap_item, const AppSettings& snap_settings) {
    if (snap_settings.proxy_mode == ProxyMode::None) {
        cmd += L" --proxy \"\"";
    } else if (snap_settings.proxy_mode == ProxyMode::Manual && !snap_settings.proxy_host.empty()) {
        std::string pxy = "http://";
        if (!snap_settings.proxy_user.empty()) {
            pxy += snap_settings.proxy_user + ":" + snap_settings.proxy_pass + "@";
        }
        pxy += snap_settings.proxy_host + ":" + std::to_string(snap_settings.proxy_port);
        cmd += L" --proxy " + utf8_to_wide(quote_cmd_arg_utf8(pxy));
    }
    if (!snap_item.referer.empty() && !contains_ci(snap_item.referer, "youtube.com")) {
        cmd += L" --referer " + utf8_to_wide(quote_cmd_arg_utf8(snap_item.referer));
    }
}

void extract_stream_headers(const JsonValue& fmt_obj, ResolvedMediaStream& st) {
    const JsonValue& hdrs = fmt_obj.get("http_headers");
    if (!hdrs.is_object()) return;
    for (const auto& kv : hdrs.as_object()) {
        std::string k = ascii_lower(kv.first);
        if (k == "user-agent") st.user_agent = kv.second.as_string();
        else if (k == "referer") st.referer = kv.second.as_string();
        else if (k == "cookie") st.cookies = kv.second.as_string();
    }
}

void cleanup_temp_files(const std::vector<std::wstring>& paths) {
    for (const auto& p : paths) {
        DeleteFileW(p.c_str());
        DeleteFileW((p + L".opendm.part").c_str());
    }
}

} // namespace

bool is_media_page_url(const std::string& url) {
    if (!is_http_url(url)) return false;
    std::string host = ascii_lower(extract_url_host(url));
    std::string lower = ascii_lower(url);
    size_t scheme = lower.find("://");
    size_t path_pos = (scheme == std::string::npos) ? std::string::npos : lower.find('/', scheme + 3);
    std::string path = (path_pos == std::string::npos) ? "" : lower.substr(path_pos);

    if (host_matches(host, "youtube.com") || host == "youtu.be") {
        if (host == "youtu.be") return path.size() > 1;
        return path.rfind("/watch", 0) == 0 || path.rfind("/shorts/", 0) == 0 ||
               path.rfind("/live/", 0) == 0 || path.rfind("/embed/", 0) == 0;
    }
    if (host_matches(host, "tiktok.com")) return !path.empty() && path != "/";
    if (host_matches(host, "facebook.com") || host == "fb.watch") {
        if (host == "fb.watch") return path.size() > 1;
        return path.find("/watch") != std::string::npos || path.find("/videos/") != std::string::npos ||
               path.find("/reel/") != std::string::npos || path.find("/share/v/") != std::string::npos ||
               path.find("/share/r/") != std::string::npos;
    }
    if (host_matches(host, "instagram.com")) {
        return path.find("/reel/") != std::string::npos || path.find("/reels/") != std::string::npos ||
               path.find("/p/") != std::string::npos || path.find("/tv/") != std::string::npos;
    }
    if (host_matches(host, "x.com") || host_matches(host, "twitter.com")) {
        return path.find("/status/") != std::string::npos;
    }
    if (host_matches(host, "vimeo.com")) return path.size() > 1;
    if (host_matches(host, "bilibili.com")) return path.find("/video/") != std::string::npos;
    if (host_matches(host, "dailymotion.com") || host == "dai.ly") {
        return host == "dai.ly" ? path.size() > 1 : path.find("/video/") != std::string::npos;
    }
    if (host_matches(host, "twitch.tv")) {
        return path.find("/videos/") != std::string::npos || path.find("/clip/") != std::string::npos ||
               host == "clips.twitch.tv";
    }
    if (host_matches(host, "soundcloud.com")) return path.size() > 1;
    if (host_matches(host, "reddit.com") || host == "v.redd.it") {
        return host == "v.redd.it" ? path.size() > 1 : path.find("/comments/") != std::string::npos;
    }
    return false;
}

std::string build_ytdlp_format_selector(const std::string& media_format, bool has_ffmpeg) {
    std::string fmt = ascii_lower(trim_ascii(media_format));
    if (fmt == "audio_mp3" || fmt == "audio_m4a") {
        return has_ffmpeg
            ? "bestaudio/best"
            : "bestaudio[ext=m4a]/bestaudio/best[ext=mp4]/best";
    }
    const char* height = nullptr;
    if (fmt == "2160p") height = "2160";
    else if (fmt == "1080p") height = "1080";
    else if (fmt == "720p") height = "720";
    else if (fmt == "480p") height = "480";
    else if (fmt == "360p") height = "360";

    if (height) {
        if (has_ffmpeg) {
            std::string h(height);
            return "bestvideo[height<=" + h + "][ext=mp4]+bestaudio[ext=m4a]/"
                   "bestvideo[height<=" + h + "]+bestaudio/"
                   "best[height<=" + h + "][ext=mp4]/best[height<=" + h + "]/best";
        }
        std::string h(height);
        return "best[height<=" + h + "][ext=mp4]/best[ext=mp4]/best";
    }

    return has_ffmpeg
        ? "bestvideo[ext=mp4]+bestaudio[ext=m4a]/bestvideo+bestaudio/best[ext=mp4]/best"
        : "best[ext=mp4]/best";
}

bool parse_ytdlp_progress_line(const std::string& line,
                               uint64_t& dl_bytes,
                               uint64_t& total_bytes,
                               double& speed_bps,
                               int64_t& eta_sec) {
    size_t pos = line.find("OPENDM_PROG|");
    if (pos == std::string::npos) return false;
    std::string payload = line.substr(pos + 12);
    while (!payload.empty() && (payload.back() == '\r' || payload.back() == '\n')) {
        payload.pop_back();
    }
    std::vector<std::string> parts;
    std::stringstream ss(payload);
    std::string tok;
    while (std::getline(ss, tok, '|')) {
        parts.push_back(tok);
    }
    if (parts.size() < 5) return false;

    dl_bytes = parse_u64_safe(parts[0]);
    uint64_t tot = parse_u64_safe(parts[1]);
    uint64_t est = parse_u64_safe(parts[2]);
    total_bytes = tot > 0 ? tot : est;
    if (total_bytes > 0 && dl_bytes > total_bytes) total_bytes = dl_bytes;
    speed_bps = parse_double_safe(parts[3]);
    eta_sec = parse_eta_safe(parts[4]);
    return true;
}

ResolvedMediaInfo parse_ytdlp_stream_json(const std::string& json_text,
                                          bool has_ffmpeg,
                                          const std::string& media_format) {
    ResolvedMediaInfo info;
    JsonValue root;
    if (!JsonValue::parse(json_text, root) || !root.is_object()) {
        return info;
    }

    info.title = root.get("title").as_string();
    const JsonValue& rfs = root.get("requested_formats");

    auto parse_one = [](const JsonValue& obj) -> ResolvedMediaStream {
        ResolvedMediaStream st;
        st.url = obj.get("url").as_string();
        st.ext = ascii_lower(trim_ascii(obj.get("ext").as_string()));
        st.protocol = ascii_lower(trim_ascii(obj.get("protocol").as_string()));
        uint64_t fs = obj.get("filesize").as_uint64(0);
        if (fs == 0) fs = obj.get("filesize_approx").as_uint64(0);
        st.filesize = fs;
        st.http_chunk_size = obj.get("downloader_options").get("http_chunk_size").as_uint64(0);
        if (st.http_chunk_size == 0 && contains_ci(st.url, "googlevideo.com")) {
            st.http_chunk_size = 10ULL * 1024ULL * 1024ULL;
        }
        extract_stream_headers(obj, st);
        return st;
    };

    if (rfs.is_array() && !rfs.as_array().empty()) {
        for (const auto& f : rfs.as_array()) {
            info.streams.push_back(parse_one(f));
        }
    } else if (!root.get("url").as_string().empty()) {
        info.streams.push_back(parse_one(root));
    }

    info.ok = !info.streams.empty();
    if (!info.ok || info.streams.size() > 2) return info;

    std::string fmt_lower = ascii_lower(trim_ascii(media_format));
    if ((info.streams.size() == 2 || fmt_lower == "audio_mp3") && !has_ffmpeg) {
        return info;
    }

    for (const auto& st : info.streams) {
        if (st.url.empty()) return info;
        if (!st.protocol.empty() && st.protocol != "https" && st.protocol != "http") {
            return info;
        }
    }
    info.can_multiconn = true;
    return info;
}

MediaDownloader::MediaDownloader(DownloadItem initial_item, AppSettings settings,
                                 RateLimiter* global_limiter, UpdateCallback on_update)
    : item_(std::move(initial_item)),
      settings_(std::move(settings)),
      global_limiter_(global_limiter),
      item_limiter_(item_.speed_limit_kbps),
      on_update_(std::move(on_update)) {
    if (item_.segments.empty()) {
        SegmentState seg;
        seg.id = 0;
        seg.status_text = "Initializing media extractor";
        item_.segments.push_back(std::move(seg));
    }
}

MediaDownloader::~MediaDownloader() {
    request_stop(true);
    wait();
}

void MediaDownloader::start() {
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true)) return;
    stop_flag_.store(false);
    pause_requested_.store(true);
    runner_ = std::thread([this]() { this->run(); });
}

void MediaDownloader::request_stop(bool as_pause) {
    pause_requested_.store(as_pause);
    stop_flag_.store(true);
    terminate_active();
}

void MediaDownloader::wait() {
    if (runner_.joinable()) {
        runner_.join();
    }
}

void MediaDownloader::set_item_speed_limit_kbps(uint64_t kbps) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.speed_limit_kbps = kbps;
        item_limiter_.set_limit_kbps(kbps);
    }
    std::lock_guard<std::mutex> lk(proc_mu_);
    if (active_task_) {
        active_task_->set_item_speed_limit_kbps(kbps);
    }
}

void MediaDownloader::update_settings(const AppSettings& settings) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        settings_ = settings;
    }
    std::lock_guard<std::mutex> lk(proc_mu_);
    if (active_task_) {
        active_task_->update_settings(settings);
    }
}

DownloadItem MediaDownloader::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return item_;
}

void MediaDownloader::notify() {
    DownloadItem snap;
    {
        std::lock_guard<std::mutex> lk(mu_);
        snap = item_;
    }
    if (on_update_) on_update_(snap);
}

void MediaDownloader::terminate_active() {
    std::lock_guard<std::mutex> lk(proc_mu_);
    if (active_task_) {
        active_task_->request_stop(pause_requested_.load());
    }
    if (active_stream_) {
        active_stream_->abort();
    }
    if (active_job_) {
        TerminateJobObject(active_job_, 1);
    }
    if (active_proc_) {
        TerminateProcess(active_proc_, 1);
    }
}

bool MediaDownloader::download_tool_file(const std::string& url, const std::wstring& dest_path,
                                         const std::string& status_label, std::string& err) {
    HttpRequestOptions opts;
    {
        std::lock_guard<std::mutex> lk(mu_);
        opts = make_http_options(item_, settings_);
        opts.referer.clear();
        opts.cookies.clear();
    }

    auto stream = HttpClient::open_range_stream(url, opts, false, 0, 0, &err);
    if (!stream) return false;

    {
        std::lock_guard<std::mutex> lk(proc_mu_);
        if (stop_flag_.load()) {
            stream->abort();
            err = "Stopped by user";
            return false;
        }
        active_stream_ = stream.get();
    }

    std::wstring tmp_path = dest_path + L".tmp";
    HANDLE hf = CreateFileW(tmp_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        std::lock_guard<std::mutex> lk(proc_mu_);
        active_stream_ = nullptr;
        err = "Failed to create tool file on disk.";
        return false;
    }

    uint64_t total_expected = stream->has_content_length() ? stream->content_length() : 0;
    uint64_t dl = 0;
    std::vector<uint8_t> buf(65536);
    bool ok = true;
    int64_t last_tick = static_cast<int64_t>(GetTickCount64());

    while (!stop_flag_.load()) {
        size_t n = 0;
        std::string rerr;
        if (!stream->read(buf.data(), buf.size(), n, &rerr)) {
            err = rerr.empty() ? "Tool download failed" : rerr;
            ok = false;
            break;
        }
        if (n == 0) break;

        DWORD written = 0;
        if (!WriteFile(hf, buf.data(), static_cast<DWORD>(n), &written, nullptr) || written != n) {
            err = "Disk write failed while downloading helper tool.";
            ok = false;
            break;
        }
        dl += n;

        int64_t now = static_cast<int64_t>(GetTickCount64());
        if (now - last_tick >= 200) {
            last_tick = now;
            {
                std::lock_guard<std::mutex> lk(mu_);
                item_.status = DownloadStatus::Probing;
                if (!item_.segments.empty()) {
                    item_.segments[0].status_text = status_label + " (" + format_bytes(dl) +
                        (total_expected > 0 ? " / " + format_bytes(total_expected) : "") + ")";
                    item_.segments[0].downloaded = dl;
                    item_.segments[0].end = total_expected > 0 ? total_expected - 1 : UINT64_MAX;
                }
                item_.downloaded_size = dl;
                item_.total_size = total_expected;
            }
            notify();
        }
    }

    CloseHandle(hf);
    {
        std::lock_guard<std::mutex> lk(proc_mu_);
        active_stream_ = nullptr;
    }

    if (!ok || stop_flag_.load()) {
        DeleteFileW(tmp_path.c_str());
        if (stop_flag_.load()) err = "Stopped by user";
        return false;
    }

    if (!MoveFileExW(tmp_path.c_str(), dest_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp_path.c_str());
        err = "Failed to finalize downloaded tool.";
        return false;
    }
    return true;
}

bool MediaDownloader::ensure_ytdlp_exe(std::wstring& out_path, std::string& err) {
    std::wstring exe_dir = get_exe_dir_w();
    std::wstring tools_dir = get_tools_dir_w();

    const std::wstring candidates[] = {
        join_path_w(join_path_w(exe_dir, L"tools"), L"yt-dlp.exe"),
        join_path_w(exe_dir, L"yt-dlp.exe"),
        join_path_w(tools_dir, L"yt-dlp.exe")
    };
    for (const auto& c : candidates) {
        if (file_exists_nonempty_w(c)) {
            out_path = c;
            return true;
        }
    }
    std::wstring in_path = search_in_path_w(L"yt-dlp.exe");
    if (!in_path.empty()) {
        out_path = in_path;
        return true;
    }

    std::wstring target = join_path_w(tools_dir, L"yt-dlp.exe");
#ifdef _WIN64
    const char* url = "https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe";
#else
    const char* url = "https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp_x86.exe";
#endif
    if (!download_tool_file(url, target, "Downloading yt-dlp engine", err)) {
        return false;
    }
    out_path = target;
    return true;
}

std::wstring MediaDownloader::ensure_ffmpeg_dir() {
    std::wstring exe_dir = get_exe_dir_w();
    std::wstring tools_dir = get_tools_dir_w();

    const std::wstring exe_tools = join_path_w(exe_dir, L"tools");
    if (file_exists_nonempty_w(join_path_w(exe_tools, L"ffmpeg.exe"))) return exe_tools;
    if (file_exists_nonempty_w(join_path_w(exe_dir, L"ffmpeg.exe"))) return exe_dir;
    if (file_exists_nonempty_w(join_path_w(tools_dir, L"ffmpeg.exe"))) return tools_dir;

    std::wstring path_ff = search_in_path_w(L"ffmpeg.exe");
    if (!path_ff.empty()) {
        size_t sl = path_ff.find_last_of(L"\\/");
        return sl == std::wstring::npos ? L"" : path_ff.substr(0, sl);
    }

    if (!is_windows_64bit() || stop_flag_.load()) return L"";

    std::wstring zip_path = join_path_w(tools_dir, L"ffmpeg.zip");
    std::string ferr;
    const char* ff_url = "https://github.com/yt-dlp/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl.zip";
    if (!download_tool_file(ff_url, zip_path, "Downloading FFmpeg muxer", ferr)) {
        DeleteFileW(zip_path.c_str());
        return L"";
    }

    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!item_.segments.empty()) {
            item_.segments[0].status_text = "Extracting FFmpeg muxer...";
        }
    }
    notify();

    std::wstring ps_cmd =
        L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \""
        L"Add-Type -AssemblyName System.IO.Compression.FileSystem; "
        L"$z=[System.IO.Compression.ZipFile]::OpenRead('" + zip_path + L"'); "
        L"foreach($e in $z.Entries){ if($e.Name -eq 'ffmpeg.exe' -or $e.Name -eq 'ffprobe.exe'){ "
        L"[System.IO.Compression.ZipFileExtensions]::ExtractToFile($e, (Join-Path '" + tools_dir + L"' $e.Name), $true) } }; "
        L"$z.Dispose()\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, ps_cmd.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, tools_dir.c_str(), &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 60000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    DeleteFileW(zip_path.c_str());

    return file_exists_nonempty_w(join_path_w(tools_dir, L"ffmpeg.exe")) ? tools_dir : L"";
}

std::wstring MediaDownloader::ensure_deno_exe() {
    std::wstring exe_dir = get_exe_dir_w();
    std::wstring tools_dir = get_tools_dir_w();

    const std::wstring candidates[] = {
        join_path_w(join_path_w(exe_dir, L"tools"), L"deno.exe"),
        join_path_w(exe_dir, L"deno.exe"),
        join_path_w(tools_dir, L"deno.exe")
    };
    for (const auto& c : candidates) {
        if (file_exists_nonempty_w(c)) return c;
    }

    std::wstring in_path = search_in_path_w(L"deno.exe");
    if (!in_path.empty()) return in_path;

    if (!is_windows_64bit() || stop_flag_.load()) return L"";

    std::wstring zip_path = join_path_w(tools_dir, L"deno.zip");
    std::string derr;
    const char* deno_url = "https://github.com/denoland/deno/releases/latest/download/deno-x86_64-pc-windows-msvc.zip";
    if (!download_tool_file(deno_url, zip_path, "Downloading Deno JS runtime", derr)) {
        DeleteFileW(zip_path.c_str());
        return L"";
    }

    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!item_.segments.empty()) {
            item_.segments[0].status_text = "Extracting Deno JS runtime...";
        }
    }
    notify();

    std::wstring ps_cmd =
        L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \""
        L"Add-Type -AssemblyName System.IO.Compression.FileSystem; "
        L"$z=[System.IO.Compression.ZipFile]::OpenRead('" + zip_path + L"'); "
        L"foreach($e in $z.Entries){ if($e.Name -eq 'deno.exe'){ "
        L"[System.IO.Compression.ZipFileExtensions]::ExtractToFile($e, (Join-Path '" + tools_dir + L"' $e.Name), $true) } }; "
        L"$z.Dispose()\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, ps_cmd.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, tools_dir.c_str(), &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 60000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    DeleteFileW(zip_path.c_str());

    std::wstring extracted = join_path_w(tools_dir, L"deno.exe");
    return file_exists_nonempty_w(extracted) ? extracted : L"";
}

bool MediaDownloader::run_capture_process(const std::wstring& cmd, const std::wstring& work_dir,
                                           bool merge_stderr, std::string& out_stdout, DWORD& out_exit) {
    out_stdout.clear();
    out_exit = 1;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRead = nullptr, hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
        return false;
    }
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    HANDLE hNul = INVALID_HANDLE_VALUE;
    if (!merge_stderr) {
        hNul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }

    HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
    if (hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    SetEnvironmentVariableW(L"PYTHONUTF8", L"1");
    SetEnvironmentVariableW(L"PYTHONIOENCODING", L"utf-8");

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = hWrite;
    si.hStdError = merge_stderr ? hWrite : (hNul != INVALID_HANDLE_VALUE ? hNul : hWrite);
    si.hStdInput = nullptr;

    std::wstring cmd_mut = cmd;
    PROCESS_INFORMATION pi{};
    BOOL created = CreateProcessW(nullptr, cmd_mut.data(), nullptr, nullptr, TRUE,
                                  CREATE_NO_WINDOW, nullptr, work_dir.c_str(), &si, &pi);
    CloseHandle(hWrite);
    if (hNul != INVALID_HANDLE_VALUE) CloseHandle(hNul);

    if (!created) {
        CloseHandle(hRead);
        if (hJob) CloseHandle(hJob);
        return false;
    }

    if (hJob) AssignProcessToJobObject(hJob, pi.hProcess);
    {
        std::lock_guard<std::mutex> lk(proc_mu_);
        active_proc_ = pi.hProcess;
        active_job_ = hJob;
        if (stop_flag_.load()) {
            if (active_job_) TerminateJobObject(active_job_, 1);
            if (active_proc_) TerminateProcess(active_proc_, 1);
        }
    }

    char rbuf[4096];
    DWORD bytes_read = 0;
    while (ReadFile(hRead, rbuf, sizeof(rbuf), &bytes_read, nullptr) && bytes_read > 0) {
        out_stdout.append(rbuf, bytes_read);
    }
    CloseHandle(hRead);

    WaitForSingleObject(pi.hProcess, 10000);
    GetExitCodeProcess(pi.hProcess, &out_exit);

    {
        std::lock_guard<std::mutex> lk(proc_mu_);
        active_proc_ = nullptr;
        active_job_ = nullptr;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (hJob) CloseHandle(hJob);
    return true;
}

bool MediaDownloader::run_multiconn_download(const DownloadItem& snap_item,
                                             const AppSettings& snap_settings,
                                             const std::wstring& ytdlp_exe,
                                             const std::wstring& ffmpeg_dir,
                                             const std::wstring& deno_exe,
                                             bool& out_should_fallback) {
    out_should_fallback = true;
    bool has_ffmpeg = !ffmpeg_dir.empty();
    std::wstring work_dir = utf8_to_wide(snap_item.save_dir);
    std::string fmt_selector = build_ytdlp_format_selector(snap_item.media_format, has_ffmpeg);
    std::string fmt_lower = ascii_lower(trim_ascii(snap_item.media_format));

    std::wstring json_cmd = quote_cmd_arg_w(ytdlp_exe) +
        L" --dump-single-json --no-playlist --no-warnings --encoding utf-8"
        L" -f " + utf8_to_wide(quote_cmd_arg_utf8(fmt_selector));
    if (!deno_exe.empty()) {
        json_cmd += L" --js-runtimes " + quote_cmd_arg_w(L"deno:" + deno_exe);
    }
    append_ytdlp_network_args(json_cmd, snap_item, snap_settings);
    json_cmd += L" " + utf8_to_wide(quote_cmd_arg_utf8(snap_item.url));

    std::string json_out;
    DWORD json_exit = 1;
    if (!run_capture_process(json_cmd, work_dir, false, json_out, json_exit)) {
        return false;
    }
    if (stop_flag_.load()) {
        out_should_fallback = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.current_speed_bps = 0.0;
            item_.eta_seconds = -1;
            item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
            if (!item_.segments.empty()) {
                item_.segments[0].status_text = pause_requested_.load() ? "Paused" : "Stopped";
            }
        }
        notify();
        return true;
    }
    if (json_exit != 0) {
        return false;
    }

    ResolvedMediaInfo info = parse_ytdlp_stream_json(json_out, has_ffmpeg, snap_item.media_format);
    if (!info.ok || !info.can_multiconn) {
        return false;
    }

    auto make_stream_opts = [&](const ResolvedMediaStream& st) {
        HttpRequestOptions opts = make_http_options(snap_item, snap_settings);
        if (!st.user_agent.empty()) opts.user_agent = st.user_agent;
        if (!st.referer.empty()) opts.referer = st.referer;
        if (!st.cookies.empty()) opts.cookies = st.cookies;
        return opts;
    };

    HttpRequestOptions probe_opts = make_stream_opts(info.streams[0]);
    ProbeResult pr = HttpClient::probe_url(info.streams[0].url, probe_opts);
    if (!pr.ok && (pr.status_code == 403 || pr.status_code == 410) && !stop_flag_.load()) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.status = DownloadStatus::Probing;
            if (!item_.segments.empty()) {
                item_.segments[0].status_text = "Waiting for stream activation (5s)...";
            }
        }
        notify();
        for (int ms = 0; ms < 5500 && !stop_flag_.load(); ms += 100) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (!stop_flag_.load()) {
            pr = HttpClient::probe_url(info.streams[0].url, probe_opts);
        }
    }

    if (stop_flag_.load()) {
        out_should_fallback = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.current_speed_bps = 0.0;
            item_.eta_seconds = -1;
            item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
            if (!item_.segments.empty()) {
                item_.segments[0].status_text = pause_requested_.load() ? "Paused" : "Stopped";
            }
        }
        notify();
        return true;
    }

    if (!pr.ok || !pr.resumable) {
        return false;
    }
    if (pr.total_size > 0) {
        info.streams[0].filesize = pr.total_size;
    }

    std::string target_ext;
    if (fmt_lower == "audio_mp3") target_ext = "mp3";
    else if (fmt_lower == "audio_m4a") target_ext = "m4a";
    else if (info.streams.size() == 2) target_ext = "mp4";
    else target_ext = !info.streams[0].ext.empty() ? info.streams[0].ext : "mp4";

    std::string cur_stem = strip_known_ext(snap_item.filename);
    std::string desired_stem;
    if (snap_item.custom_filename && !is_generic_stem(cur_stem)) {
        desired_stem = sanitize_filename(cur_stem);
    } else if (!info.title.empty()) {
        desired_stem = sanitize_filename(truncate_utf8_bytes(info.title, 120));
    }
    if (desired_stem.empty()) desired_stem = "opendm_media";

    std::string final_filename = ensure_unique_filepath(snap_item.save_dir, desired_stem + "." + target_ext);
    std::wstring final_path = join_path_w(work_dir, utf8_to_wide(final_filename));

    bool needs_ffmpeg = (info.streams.size() == 2) ||
                        (fmt_lower == "audio_mp3") ||
                        (fmt_lower == "audio_m4a" && info.streams[0].ext != "m4a");
    if (needs_ffmpeg && !has_ffmpeg) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.filename = final_filename;
        if (!info.streams.empty() && is_http_url(info.streams[0].url)) {
            item_.final_url = info.streams[0].url;
        }
        if (item_.referer.empty() && is_http_url(snap_item.url)) {
            item_.referer = snap_item.url;
        }
        item_.status = DownloadStatus::Downloading;
        item_.resumable = true;
    }
    notify();

    std::vector<std::wstring> temp_paths;
    std::vector<std::string> temp_names;
    if (needs_ffmpeg) {
        for (size_t idx = 0; idx < info.streams.size(); ++idx) {
            std::string ext = info.streams[idx].ext.empty() ? "bin" : info.streams[idx].ext;
            std::string tname = ".opendm_m" + std::to_string(snap_item.id) + "_" + std::to_string(idx) + "." + ext;
            temp_names.push_back(tname);
            temp_paths.push_back(join_path_w(work_dir, utf8_to_wide(tname)));
        }
    } else {
        temp_names.push_back(final_filename);
        temp_paths.push_back(final_path);
    }

    uint64_t prior_bytes = 0;
    for (size_t idx = 0; idx < info.streams.size(); ++idx) {
        const auto& st = info.streams[idx];
        uint64_t rem_streams_est = (info.streams.size() == 2 && idx == 0) ? info.streams[1].filesize : 0;

        DownloadItem sub_item;
        {
            std::lock_guard<std::mutex> lk(mu_);
            sub_item.id = item_.id;
            sub_item.max_connections = std::max(1, std::min(32, item_.max_connections));
            sub_item.speed_limit_kbps = item_.speed_limit_kbps;
        }
        sub_item.url = st.url;
        sub_item.save_dir = snap_item.save_dir;
        sub_item.filename = temp_names[idx];
        sub_item.custom_filename = true;
        sub_item.user_agent = !st.user_agent.empty() ? st.user_agent : snap_item.user_agent;
        sub_item.referer = st.referer;
        sub_item.cookies = st.cookies;

        AppSettings cur_settings;
        {
            std::lock_guard<std::mutex> lk(mu_);
            cur_settings = settings_;
        }

        auto sub_cb = [&](const DownloadItem& sub_snap) {
            if (stop_flag_.load()) return;
            uint64_t cur_tot = sub_snap.total_size > 0 ? sub_snap.total_size : st.filesize;
            uint64_t combined_tot = prior_bytes + cur_tot + rem_streams_est;
            uint64_t combined_dl = prior_bytes + sub_snap.downloaded_size;

            std::vector<SegmentState> mapped;
            mapped.reserve(sub_snap.segments.size() + 1);
            if (idx == 1 && prior_bytes > 0) {
                SegmentState vdone;
                vdone.id = 0;
                vdone.start = 0;
                vdone.end = prior_bytes - 1;
                vdone.downloaded = prior_bytes;
                vdone.status_text = "Video complete";
                mapped.push_back(std::move(vdone));
            }
            for (auto s : sub_snap.segments) {
                if (idx == 1 && prior_bytes > 0) {
                    s.start += prior_bytes;
                    if (s.end != UINT64_MAX) s.end += prior_bytes;
                    s.status_text = "Audio: " + s.status_text;
                } else if (info.streams.size() == 2) {
                    s.status_text = "Video: " + s.status_text;
                }
                mapped.push_back(std::move(s));
            }

            {
                std::lock_guard<std::mutex> lk(mu_);
                item_.status = DownloadStatus::Downloading;
                item_.total_size = combined_tot;
                item_.downloaded_size = combined_dl;
                item_.current_speed_bps = sub_snap.current_speed_bps;
                if (combined_tot > combined_dl && sub_snap.current_speed_bps > 1.0) {
                    item_.eta_seconds = static_cast<int64_t>(
                        static_cast<double>(combined_tot - combined_dl) / sub_snap.current_speed_bps);
                } else {
                    item_.eta_seconds = sub_snap.eta_seconds;
                }
                if (!mapped.empty()) {
                    item_.segments = std::move(mapped);
                }
            }
            notify();
        };

        auto sub_task = std::make_unique<DownloadTask>(sub_item, cur_settings, global_limiter_, sub_cb);
        sub_task->set_max_range_chunk_bytes(st.http_chunk_size);
        sub_task->set_send_if_range(false);

        bool already_stopped = false;
        {
            std::lock_guard<std::mutex> lk(proc_mu_);
            already_stopped = stop_flag_.load();
            if (!already_stopped) {
                active_task_ = sub_task.get();
            }
        }
        if (!already_stopped) {
            sub_task->start();
            sub_task->wait();
            std::lock_guard<std::mutex> lk(proc_mu_);
            active_task_ = nullptr;
        }

        DownloadItem sub_final = sub_task->snapshot();
        if (stop_flag_.load()) {
            cleanup_temp_files(temp_paths);
            out_should_fallback = false;
            {
                std::lock_guard<std::mutex> lk(mu_);
                item_.current_speed_bps = 0.0;
                item_.eta_seconds = -1;
                item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
                for (auto& s : item_.segments) {
                    s.status_text = pause_requested_.load() ? "Paused" : "Stopped";
                }
            }
            notify();
            return true;
        }

        if (sub_final.status != DownloadStatus::Completed || !file_exists_nonempty_w(temp_paths[idx])) {
            cleanup_temp_files(temp_paths);
            return false;
        }

        uint64_t part_sz = get_file_size_w(temp_paths[idx]);
        prior_bytes += (part_sz > 0 ? part_sz : sub_final.downloaded_size);
    }

    if (needs_ffmpeg) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.current_speed_bps = 0.0;
            item_.eta_seconds = 0;
            std::string msg = (fmt_lower == "audio_mp3") ? "Converting to MP3..." : "Merging video & audio...";
            for (auto& s : item_.segments) {
                s.status_text = msg;
            }
        }
        notify();

        std::wstring ffmpeg_exe = join_path_w(ffmpeg_dir, L"ffmpeg.exe");
        std::wstring ff_cmd = quote_cmd_arg_w(ffmpeg_exe) + L" -y -hide_banner -loglevel error";
        if (info.streams.size() == 2) {
            ff_cmd += L" -i " + quote_cmd_arg_w(temp_paths[0]) +
                      L" -i " + quote_cmd_arg_w(temp_paths[1]) +
                      L" -c copy -movflags +faststart " + quote_cmd_arg_w(final_path);
        } else if (fmt_lower == "audio_mp3") {
            ff_cmd += L" -i " + quote_cmd_arg_w(temp_paths[0]) +
                      L" -vn -c:a libmp3lame -q:a 0 " + quote_cmd_arg_w(final_path);
        } else {
            ff_cmd += L" -i " + quote_cmd_arg_w(temp_paths[0]) +
                      L" -vn -c:a aac -b:a 192k -movflags +faststart " + quote_cmd_arg_w(final_path);
        }

        std::string ff_out;
        DWORD ff_exit = 1;
        bool ff_ran = run_capture_process(ff_cmd, work_dir, true, ff_out, ff_exit);

        if ((!ff_ran || ff_exit != 0) && info.streams.size() == 2 && !stop_flag_.load()) {
            DeleteFileW(final_path.c_str());
            std::wstring retry_cmd = quote_cmd_arg_w(ffmpeg_exe) + L" -y -hide_banner -loglevel error"
                L" -i " + quote_cmd_arg_w(temp_paths[0]) +
                L" -i " + quote_cmd_arg_w(temp_paths[1]) +
                L" -c:v copy -c:a aac -b:a 192k -movflags +faststart " + quote_cmd_arg_w(final_path);
            run_capture_process(retry_cmd, work_dir, true, ff_out, ff_exit);
        }

        cleanup_temp_files(temp_paths);

        if (stop_flag_.load()) {
            DeleteFileW(final_path.c_str());
            out_should_fallback = false;
            {
                std::lock_guard<std::mutex> lk(mu_);
                item_.current_speed_bps = 0.0;
                item_.eta_seconds = -1;
                item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
            }
            notify();
            return true;
        }

        if (ff_exit != 0 || !file_exists_nonempty_w(final_path)) {
            DeleteFileW(final_path.c_str());
            return false;
        }
    }

    uint64_t real_sz = get_file_size_w(final_path);
    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.current_speed_bps = 0.0;
        item_.eta_seconds = -1;
        if (real_sz > 0) {
            item_.total_size = real_sz;
            item_.downloaded_size = real_sz;
            for (auto& s : item_.segments) {
                s.status_text = "Complete";
            }
        }
        item_.filename = final_filename;
        item_.status = DownloadStatus::Completed;
        item_.error_message.clear();
    }
    notify();
    out_should_fallback = false;
    return true;
}

void MediaDownloader::run() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.status = DownloadStatus::Probing;
        item_.resumable = true;
        item_.error_message.clear();
        if (!item_.segments.empty()) {
            item_.segments[0].status_text = "Preparing extractor";
        }
    }
    notify();

    std::wstring ytdlp_exe;
    std::string tool_err;
    if (!ensure_ytdlp_exe(ytdlp_exe, tool_err)) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.status = stop_flag_.load()
                ? (pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped)
                : DownloadStatus::Error;
            item_.error_message = tool_err;
            item_.current_speed_bps = 0.0;
            item_.eta_seconds = -1;
            running_.store(false);
        }
        notify();
        return;
    }

    if (stop_flag_.load()) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
            running_.store(false);
        }
        notify();
        return;
    }

    std::wstring ffmpeg_dir = ensure_ffmpeg_dir();
    if (stop_flag_.load()) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
            running_.store(false);
        }
        notify();
        return;
    }

    std::wstring deno_exe = ensure_deno_exe();
    if (stop_flag_.load()) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
            running_.store(false);
        }
        notify();
        return;
    }

    DownloadItem snap_item;
    AppSettings snap_settings;
    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.status = DownloadStatus::Downloading;
        item_.downloaded_size = 0;
        item_.total_size = 0;
        if (!item_.segments.empty()) {
            item_.segments[0].status_text = "Resolving media streams";
            item_.segments[0].downloaded = 0;
        }
        snap_item = item_;
        snap_settings = settings_;
    }
    notify();

    ensure_directory_exists_w(utf8_to_wide(snap_item.save_dir));

    bool should_fallback = true;
    if (run_multiconn_download(snap_item, snap_settings, ytdlp_exe, ffmpeg_dir, deno_exe, should_fallback)) {
        running_.store(false);
        return;
    }

    if (stop_flag_.load()) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.current_speed_bps = 0.0;
            item_.eta_seconds = -1;
            item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
        }
        running_.store(false);
        notify();
        return;
    }
    if (!should_fallback) {
        running_.store(false);
        return;
    }

    run_ytdlp_fallback(snap_item, snap_settings, ytdlp_exe, ffmpeg_dir, deno_exe);
}

void MediaDownloader::run_ytdlp_fallback(const DownloadItem& snap_item,
                                         const AppSettings& snap_settings,
                                         const std::wstring& ytdlp_exe,
                                         const std::wstring& ffmpeg_dir,
                                         const std::wstring& deno_exe) {
    bool has_ffmpeg = !ffmpeg_dir.empty();
    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.status = DownloadStatus::Downloading;
        item_.downloaded_size = 0;
        item_.total_size = 0;
        item_.segments.clear();
        SegmentState seg;
        seg.id = 0;
        seg.status_text = "Connecting fallback stream";
        item_.segments.push_back(std::move(seg));
    }
    notify();

    std::string fmt_selector = build_ytdlp_format_selector(snap_item.media_format, has_ffmpeg);
    std::string fmt_lower = ascii_lower(trim_ascii(snap_item.media_format));

    std::string stem = strip_known_ext(snap_item.filename);
    std::wstring out_template;
    if (snap_item.custom_filename && !is_generic_stem(stem)) {
        std::string safe_stem = escape_ytdlp_template_literal(sanitize_filename(stem));
        out_template = join_path_w(utf8_to_wide(snap_item.save_dir), utf8_to_wide(safe_stem + ".%(ext)s"));
    } else {
        out_template = join_path_w(utf8_to_wide(snap_item.save_dir), L"%(title).120B.%(ext)s");
    }

    std::wstring cmd = quote_cmd_arg_w(ytdlp_exe) +
        L" --newline --progress --no-quiet --no-playlist -c --windows-filenames --encoding utf-8"
        L" --retries 5 --fragment-retries 5"
        L" --concurrent-fragments " + std::to_wstring(std::max(1, std::min(8, snap_item.max_connections))) +
        L" --progress-template \"download:OPENDM_PROG|%(progress.downloaded_bytes)s|%(progress.total_bytes)s|%(progress.total_bytes_estimate)s|%(progress.speed)s|%(progress.eta)s\""
        L" --print \"before_dl:OPENDM_URL|%(url)s\""
        L" --print \"after_move:OPENDM_FINAL|%(filepath)s\""
        L" -f " + utf8_to_wide(quote_cmd_arg_utf8(fmt_selector));

    if (!deno_exe.empty()) {
        cmd += L" --js-runtimes " + quote_cmd_arg_w(L"deno:" + deno_exe);
    }

    if (has_ffmpeg) {
        cmd += L" --ffmpeg-location " + quote_cmd_arg_w(ffmpeg_dir);
        if (fmt_lower == "audio_mp3") {
            cmd += L" -x --audio-format mp3 --audio-quality 0";
        } else if (fmt_lower == "audio_m4a") {
            cmd += L" -x --audio-format m4a";
        } else {
            cmd += L" --merge-output-format mp4";
        }
    }

    uint64_t eff_limit_kbps = snap_item.speed_limit_kbps;
    if (snap_settings.global_speed_limit_enabled && snap_settings.global_speed_limit_kbps > 0) {
        eff_limit_kbps = eff_limit_kbps > 0
            ? std::min(eff_limit_kbps, snap_settings.global_speed_limit_kbps)
            : snap_settings.global_speed_limit_kbps;
    }
    if (eff_limit_kbps > 0) {
        cmd += L" --limit-rate " + std::to_wstring(eff_limit_kbps) + L"K";
    }

    append_ytdlp_network_args(cmd, snap_item, snap_settings);

    cmd += L" -o " + quote_cmd_arg_w(out_template) + L" " + utf8_to_wide(quote_cmd_arg_utf8(snap_item.url));

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRead = nullptr, hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.status = DownloadStatus::Error;
            item_.error_message = "CreatePipe failed";
            running_.store(false);
        }
        notify();
        return;
    }
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
    if (hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    SetEnvironmentVariableW(L"PYTHONUTF8", L"1");
    SetEnvironmentVariableW(L"PYTHONIOENCODING", L"utf-8");

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    BOOL created = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                  CREATE_NO_WINDOW, nullptr, utf8_to_wide(snap_item.save_dir).c_str(), &si, &pi);
    CloseHandle(hWrite);

    if (!created) {
        CloseHandle(hRead);
        if (hJob) CloseHandle(hJob);
        {
            std::lock_guard<std::mutex> lk(mu_);
            item_.status = DownloadStatus::Error;
            item_.error_message = "Failed to launch yt-dlp process (error " + std::to_string(GetLastError()) + ")";
            running_.store(false);
        }
        notify();
        return;
    }

    if (hJob) AssignProcessToJobObject(hJob, pi.hProcess);
    {
        std::lock_guard<std::mutex> lk(proc_mu_);
        active_proc_ = pi.hProcess;
        active_job_ = hJob;
        if (stop_flag_.load()) {
            if (active_job_) TerminateJobObject(active_job_, 1);
            if (active_proc_) TerminateProcess(active_proc_, 1);
        }
    }

    std::string line_buf;
    char rbuf[4096];
    DWORD bytes_read = 0;
    std::string final_filepath;
    std::string last_err_line;
    int64_t last_notify_ms = 0;

    auto process_line = [&](const std::string& raw) {
        std::string line = trim_ascii(raw);
        if (line.empty()) return;

        uint64_t dl = 0, tot = 0;
        double spd = 0.0;
        int64_t eta = -1;
        if (parse_ytdlp_progress_line(line, dl, tot, spd, eta)) {
            int64_t now = static_cast<int64_t>(GetTickCount64());
            {
                std::lock_guard<std::mutex> lk(mu_);
                item_.downloaded_size = dl;
                item_.total_size = tot;
                item_.current_speed_bps = spd;
                item_.eta_seconds = eta;
                if (!item_.segments.empty()) {
                    item_.segments[0].downloaded = dl;
                    item_.segments[0].end = tot > 0 ? tot - 1 : UINT64_MAX;
                    item_.segments[0].status_text = (spd > 0.0) ? "Downloading media" : "Connecting";
                }
            }
            if (now - last_notify_ms >= 200) {
                last_notify_ms = now;
                notify();
            }
            return;
        }

        size_t upos = line.find("OPENDM_URL|");
        if (upos != std::string::npos) {
            std::string direct_u = trim_ascii(line.substr(upos + 11));
            if (is_http_url(direct_u)) {
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    item_.final_url = direct_u;
                    if (item_.referer.empty() && is_http_url(snap_item.url)) {
                        item_.referer = snap_item.url;
                    }
                }
                notify();
            }
            return;
        }

        size_t fpos = line.find("OPENDM_FINAL|");
        if (fpos != std::string::npos) {
            final_filepath = trim_ascii(line.substr(fpos + 13));
            return;
        }

        if (contains_ci(line, "Merger") || contains_ci(line, "ExtractAudio") || contains_ci(line, "ffmpeg")) {
            {
                std::lock_guard<std::mutex> lk(mu_);
                item_.current_speed_bps = 0.0;
                if (!item_.segments.empty()) {
                    item_.segments[0].status_text = "Merging / converting media";
                }
            }
            notify();
        } else if (line.rfind("ERROR:", 0) == 0) {
            last_err_line = line;
        }
    };

    while (ReadFile(hRead, rbuf, sizeof(rbuf), &bytes_read, nullptr) && bytes_read > 0) {
        line_buf.append(rbuf, bytes_read);
        size_t nl = 0;
        while ((nl = line_buf.find_first_of("\r\n")) != std::string::npos) {
            process_line(line_buf.substr(0, nl));
            line_buf.erase(0, nl + 1);
        }
    }
    if (!line_buf.empty()) process_line(line_buf);
    CloseHandle(hRead);

    WaitForSingleObject(pi.hProcess, 5000);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);

    {
        std::lock_guard<std::mutex> lk(proc_mu_);
        active_proc_ = nullptr;
        active_job_ = nullptr;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (hJob) CloseHandle(hJob);

    {
        std::lock_guard<std::mutex> lk(mu_);
        item_.current_speed_bps = 0.0;
        item_.eta_seconds = -1;
        if (stop_flag_.load()) {
            item_.status = pause_requested_.load() ? DownloadStatus::Paused : DownloadStatus::Stopped;
            if (!item_.segments.empty()) {
                item_.segments[0].status_text = pause_requested_.load() ? "Paused" : "Stopped";
            }
        } else if (exit_code == 0) {
            if (!final_filepath.empty()) {
                std::wstring wf = utf8_to_wide(final_filepath);
                uint64_t real_sz = get_file_size_w(wf);
                if (real_sz > 0) {
                    item_.total_size = real_sz;
                    item_.downloaded_size = real_sz;
                    if (!item_.segments.empty()) {
                        item_.segments[0].start = 0;
                        item_.segments[0].end = real_sz - 1;
                        item_.segments[0].downloaded = real_sz;
                    }
                }
                size_t sl = wf.find_last_of(L"\\/");
                if (sl != std::wstring::npos) {
                    item_.save_dir = wide_to_utf8(wf.substr(0, sl));
                    item_.filename = wide_to_utf8(wf.substr(sl + 1));
                } else {
                    item_.filename = final_filepath;
                }
            }
            if (!item_.segments.empty()) item_.segments[0].status_text = "Complete";
            item_.status = DownloadStatus::Completed;
        } else {
            item_.status = DownloadStatus::Error;
            item_.error_message = !last_err_line.empty()
                ? last_err_line
                : ("Media extractor failed (exit code " + std::to_string(exit_code) + ")");
            if (!item_.segments.empty()) item_.segments[0].status_text = "Error";
        }
    }

    running_.store(false);
    notify();
}

} // namespace opendm
