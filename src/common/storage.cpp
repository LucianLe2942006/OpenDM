#include "storage.h"
#include "json.h"
#include "utf8.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>

namespace opendm {

std::wstring get_exe_dir_w() {
    wchar_t path[MAX_PATH * 2]{};
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
    std::wstring s(path, len);
    size_t slash = s.find_last_of(L"\\/");
    if (slash != std::wstring::npos) s.resize(slash);
    return s;
}

static std::string get_known_downloads_dir_utf8() {
    PWSTR p = nullptr;
    std::string res;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &p)) && p) {
        res = wide_to_utf8(p);
        CoTaskMemFree(p);
    }
    if (res.empty()) {
        wchar_t buf[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH) > 0) {
            res = wide_to_utf8(join_path_w(buf, L"Downloads"));
        } else {
            res = "C:\\Downloads";
        }
    }
    return res;
}

std::wstring get_default_data_dir_w() {
    std::wstring exe_dir = get_exe_dir_w();
    std::wstring flag = join_path_w(exe_dir, L"portable.flag");
    if (GetFileAttributesW(flag.c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::wstring d = join_path_w(exe_dir, L"data");
        ensure_directory_exists_w(d);
        return d;
    }
    wchar_t appdata[MAX_PATH * 2]{};
    if (GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH * 2) > 0) {
        std::wstring d = join_path_w(appdata, L"OpenDM");
        ensure_directory_exists_w(d);
        return d;
    }
    std::wstring d = join_path_w(exe_dir, L"data");
    ensure_directory_exists_w(d);
    return d;
}

AppSettings make_default_settings() {
    AppSettings s;
    std::string dl_root = get_known_downloads_dir_utf8();
    s.default_save_dir = dl_root;
    s.temp_dir = wide_to_utf8(join_path_w(utf8_to_wide(dl_root), L".OpenDM_Temp"));
    s.categories = {
        {"Compressed", "ZIP RAR 7Z GZ TAR BZ2 XZ ACE ARJ LZH R0* R1* SIT SITX Z",
         wide_to_utf8(join_path_w(utf8_to_wide(dl_root), L"Compressed"))},
        {"Documents", "DOC DOCX PDF XLS XLSX PPT PPTX TXT RTF ODT CSV EPUB",
         wide_to_utf8(join_path_w(utf8_to_wide(dl_root), L"Documents"))},
        {"Music", "MP3 AAC FLAC WAV WMA OGG M4A MPA AIF",
         wide_to_utf8(join_path_w(utf8_to_wide(dl_root), L"Music"))},
        {"Programs", "EXE MSI MSU DEB RPM DMG IMG ISO BIN",
         wide_to_utf8(join_path_w(utf8_to_wide(dl_root), L"Programs"))},
        {"Video", "MP4 MKV AVI WEBM MOV FLV WMV M4V MPEG MPG MPE 3GP ASF QT RM RMVB OGV M3U8 TS",
         wide_to_utf8(join_path_w(utf8_to_wide(dl_root), L"Video"))}
    };
    return s;
}

std::vector<QueueConfig> make_default_queues() {
    QueueConfig main_q;
    main_q.id = 1;
    main_q.name = "Main Download Queue";
    main_q.max_concurrent = 4;

    QueueConfig sync_q;
    sync_q.id = 2;
    sync_q.name = "Synchronization Queue";
    sync_q.max_concurrent = 2;

    return {main_q, sync_q};
}

static bool read_file_utf8(const std::wstring& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > 64 * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD total = 0;
    while (total < out.size()) {
        DWORD chunk = 0;
        if (!ReadFile(h, out.data() + total, static_cast<DWORD>(out.size() - total), &chunk, nullptr) || chunk == 0) {
            break;
        }
        total += chunk;
    }
    out.resize(total);
    CloseHandle(h);
    return true;
}

static bool write_file_atomic_utf8(const std::wstring& path, const std::string& content) {
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    size_t written_total = 0;
    bool ok = true;
    while (written_total < content.size()) {
        DWORD chunk = static_cast<DWORD>(content.size() - written_total);
        DWORD written = 0;
        if (!WriteFile(h, content.data() + written_total, chunk, &written, nullptr) || written == 0) {
            ok = false;
            break;
        }
        written_total += written;
    }
    FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

static JsonValue serialize_settings(const AppSettings& s) {
    JsonValue j = JsonValue::make_object();
    j.set("launch_at_startup", s.launch_at_startup);
    j.set("start_minimized", s.start_minimized);
    j.set("minimize_to_tray", s.minimize_to_tray);
    j.set("clipboard_monitor", s.clipboard_monitor);
    j.set("show_drop_target", s.show_drop_target);
    j.set("show_complete_dialog", s.show_complete_dialog);
    j.set("sound_enabled", s.sound_enabled);
    j.set("portable_mode", s.portable_mode);
    j.set("remember_speed_limit", s.remember_speed_limit);
    j.set("default_connections", s.default_connections);
    j.set("connect_timeout_sec", s.connect_timeout_sec);
    j.set("max_retries", s.max_retries);
    j.set("retry_delay_sec", s.retry_delay_sec);
    j.set("global_speed_limit_enabled", s.global_speed_limit_enabled);
    j.set("global_speed_limit_kbps", s.global_speed_limit_kbps);
    j.set("proxy_mode", static_cast<int>(s.proxy_mode));
    j.set("proxy_host", s.proxy_host);
    j.set("proxy_port", s.proxy_port);
    j.set("proxy_user", s.proxy_user);
    j.set("proxy_pass", s.proxy_pass);
    j.set("proxy_bypass", s.proxy_bypass);
    j.set("default_save_dir", s.default_save_dir);
    j.set("temp_dir", s.temp_dir);
    j.set("user_agent", s.user_agent);
    j.set("excluded_sites", s.excluded_sites);
    j.set("intercepted_extensions", s.intercepted_extensions);
    j.set("language", s.language);
    j.set("theme_mode", static_cast<int>(s.theme_mode));
    j.set("liquid_glass", s.liquid_glass);
    j.set("duplicate_policy", static_cast<int>(s.duplicate_policy));
    j.set("antivirus_path", s.antivirus_path);
    j.set("antivirus_args", s.antivirus_args);

    JsonValue logins = JsonValue::make_array();
    for (const auto& l : s.site_logins) {
        JsonValue jl = JsonValue::make_object();
        jl.set("host_pattern", l.host_pattern);
        jl.set("username", l.username);
        jl.set("password", l.password);
        logins.push_back(std::move(jl));
    }
    j.set("site_logins", std::move(logins));

    JsonValue host_limits = JsonValue::make_array();
    for (const auto& h : s.host_connection_rules) {
        JsonValue jh = JsonValue::make_object();
        jh.set("host_pattern", h.host_pattern);
        jh.set("max_connections", h.max_connections);
        host_limits.push_back(std::move(jh));
    }
    j.set("host_connection_rules", std::move(host_limits));

    JsonValue cats = JsonValue::make_array();
    for (const auto& c : s.categories) {
        JsonValue jc = JsonValue::make_object();
        jc.set("name", c.name);
        jc.set("extensions", c.extensions);
        jc.set("default_dir", c.default_dir);
        cats.push_back(std::move(jc));
    }
    j.set("categories", std::move(cats));
    return j;
}

static void deserialize_settings(const JsonValue& j, AppSettings& s) {
    if (!j.is_object()) return;
    if (j.has("launch_at_startup")) s.launch_at_startup = j.get("launch_at_startup").as_bool(s.launch_at_startup);
    if (j.has("start_minimized")) s.start_minimized = j.get("start_minimized").as_bool(s.start_minimized);
    if (j.has("minimize_to_tray")) s.minimize_to_tray = j.get("minimize_to_tray").as_bool(s.minimize_to_tray);
    if (j.has("clipboard_monitor")) s.clipboard_monitor = j.get("clipboard_monitor").as_bool(s.clipboard_monitor);
    if (j.has("show_drop_target")) s.show_drop_target = j.get("show_drop_target").as_bool(s.show_drop_target);
    if (j.has("show_complete_dialog")) s.show_complete_dialog = j.get("show_complete_dialog").as_bool(s.show_complete_dialog);
    if (j.has("sound_enabled")) s.sound_enabled = j.get("sound_enabled").as_bool(s.sound_enabled);
    if (j.has("portable_mode")) s.portable_mode = j.get("portable_mode").as_bool(s.portable_mode);
    if (j.has("remember_speed_limit")) s.remember_speed_limit = j.get("remember_speed_limit").as_bool(s.remember_speed_limit);
    if (j.has("default_connections")) {
        int c = static_cast<int>(j.get("default_connections").as_int(s.default_connections));
        s.default_connections = (c < 1) ? 1 : (c > 32 ? 32 : c);
    }
    if (j.has("connect_timeout_sec")) s.connect_timeout_sec = static_cast<int>(j.get("connect_timeout_sec").as_int(s.connect_timeout_sec));
    if (j.has("max_retries")) s.max_retries = static_cast<int>(j.get("max_retries").as_int(s.max_retries));
    if (j.has("retry_delay_sec")) s.retry_delay_sec = static_cast<int>(j.get("retry_delay_sec").as_int(s.retry_delay_sec));
    if (j.has("global_speed_limit_enabled")) s.global_speed_limit_enabled = j.get("global_speed_limit_enabled").as_bool(s.global_speed_limit_enabled);
    if (j.has("global_speed_limit_kbps")) s.global_speed_limit_kbps = j.get("global_speed_limit_kbps").as_uint64(s.global_speed_limit_kbps);
    if (j.has("proxy_mode")) s.proxy_mode = static_cast<ProxyMode>(j.get("proxy_mode").as_int(0));
    if (j.has("proxy_host")) s.proxy_host = j.get("proxy_host").as_string(s.proxy_host);
    if (j.has("proxy_port")) s.proxy_port = static_cast<int>(j.get("proxy_port").as_int(s.proxy_port));
    if (j.has("proxy_user")) s.proxy_user = j.get("proxy_user").as_string(s.proxy_user);
    if (j.has("proxy_pass")) s.proxy_pass = j.get("proxy_pass").as_string(s.proxy_pass);
    if (j.has("proxy_bypass")) s.proxy_bypass = j.get("proxy_bypass").as_string(s.proxy_bypass);
    if (j.has("default_save_dir") && !j.get("default_save_dir").as_string().empty()) {
        s.default_save_dir = j.get("default_save_dir").as_string();
    }
    if (j.has("temp_dir") && !j.get("temp_dir").as_string().empty()) {
        s.temp_dir = j.get("temp_dir").as_string();
    }
    if (j.has("user_agent") && !j.get("user_agent").as_string().empty()) {
        s.user_agent = j.get("user_agent").as_string();
    }
    if (j.has("excluded_sites")) s.excluded_sites = j.get("excluded_sites").as_string();
    if (j.has("intercepted_extensions")) s.intercepted_extensions = j.get("intercepted_extensions").as_string(s.intercepted_extensions);
    if (j.has("language")) {
        std::string lang = j.get("language").as_string("en");
        s.language = (lang == "vi") ? "vi" : "en";
    }
    if (j.has("theme_mode")) {
        int tm = static_cast<int>(j.get("theme_mode").as_int(static_cast<int>(ThemeMode::System)));
        if (tm < 0 || tm > 2) tm = static_cast<int>(ThemeMode::System);
        s.theme_mode = static_cast<ThemeMode>(tm);
    }
    if (j.has("liquid_glass")) s.liquid_glass = j.get("liquid_glass").as_bool(s.liquid_glass);
    if (j.has("duplicate_policy")) {
        int dp = static_cast<int>(j.get("duplicate_policy").as_int(0));
        if (dp < 0 || dp > 3) dp = 0;
        s.duplicate_policy = static_cast<DuplicatePolicy>(dp);
    }
    if (j.has("antivirus_path")) s.antivirus_path = j.get("antivirus_path").as_string();
    if (j.has("antivirus_args")) s.antivirus_args = j.get("antivirus_args").as_string(s.antivirus_args);

    if (j.has("site_logins") && j.get("site_logins").is_array()) {
        s.site_logins.clear();
        for (const auto& jl : j.get("site_logins").as_array()) {
            SiteLoginRule r;
            r.host_pattern = trim_ascii(jl.get("host_pattern").as_string());
            r.username = jl.get("username").as_string();
            r.password = jl.get("password").as_string();
            if (!r.host_pattern.empty()) s.site_logins.push_back(std::move(r));
        }
    }

    if (j.has("host_connection_rules") && j.get("host_connection_rules").is_array()) {
        s.host_connection_rules.clear();
        for (const auto& jh : j.get("host_connection_rules").as_array()) {
            HostConnectionRule r;
            r.host_pattern = trim_ascii(jh.get("host_pattern").as_string());
            r.max_connections = static_cast<int>(jh.get("max_connections").as_int(4));
            if (r.max_connections < 1) r.max_connections = 1;
            if (r.max_connections > 32) r.max_connections = 32;
            if (!r.host_pattern.empty()) s.host_connection_rules.push_back(std::move(r));
        }
    }

    if (j.has("categories") && j.get("categories").is_array() && !j.get("categories").as_array().empty()) {
        s.categories.clear();
        for (const auto& jc : j.get("categories").as_array()) {
            CategoryRule r;
            r.name = jc.get("name").as_string();
            r.extensions = jc.get("extensions").as_string();
            r.default_dir = jc.get("default_dir").as_string();
            if (!r.name.empty()) s.categories.push_back(std::move(r));
        }
    }
}

bool load_state_from_dir(const std::wstring& data_dir, PersistedState& out_state) {
    out_state = PersistedState{};
    out_state.settings = make_default_settings();
    out_state.queues = make_default_queues();

    std::string raw;
    if (!read_file_utf8(join_path_w(data_dir, L"state.json"), raw)) {
        return false;
    }

    JsonValue root;
    if (!JsonValue::parse(raw, root) || !root.is_object()) {
        return false;
    }

    out_state.next_download_id = root.get("next_download_id").as_uint64(1);
    out_state.next_queue_id = static_cast<uint32_t>(root.get("next_queue_id").as_int(3));
    if (root.has("settings")) {
        deserialize_settings(root.get("settings"), out_state.settings);
    }

    if (root.has("queues") && root.get("queues").is_array() && !root.get("queues").as_array().empty()) {
        out_state.queues.clear();
        for (const auto& jq : root.get("queues").as_array()) {
            QueueConfig q;
            q.id = static_cast<uint32_t>(jq.get("id").as_int(1));
            q.name = jq.get("name").as_string("Queue");
            q.max_concurrent = static_cast<int>(jq.get("max_concurrent").as_int(4));
            if (q.max_concurrent < 1) q.max_concurrent = 1;
            q.schedule_enabled = jq.get("schedule_enabled").as_bool(false);
            q.start_hour = static_cast<int>(jq.get("start_hour").as_int(0));
            q.start_minute = static_cast<int>(jq.get("start_minute").as_int(0));
            q.stop_enabled = jq.get("stop_enabled").as_bool(false);
            q.stop_hour = static_cast<int>(jq.get("stop_hour").as_int(6));
            q.stop_minute = static_cast<int>(jq.get("stop_minute").as_int(0));
            q.on_complete_action = static_cast<CompletionAction>(jq.get("on_complete_action").as_int(0));
            if (jq.has("item_ids") && jq.get("item_ids").is_array()) {
                for (const auto& idv : jq.get("item_ids").as_array()) {
                    q.item_ids.push_back(idv.as_uint64(0));
                }
            }
            out_state.queues.push_back(std::move(q));
        }
    }

    if (root.has("downloads") && root.get("downloads").is_array()) {
        for (const auto& jd : root.get("downloads").as_array()) {
            DownloadItem d;
            d.id = jd.get("id").as_uint64(0);
            d.url = jd.get("url").as_string();
            d.final_url = jd.get("final_url").as_string();
            d.filename = jd.get("filename").as_string();
            d.save_dir = jd.get("save_dir").as_string();
            d.category = jd.get("category").as_string("General");
            d.queue_id = static_cast<uint32_t>(jd.get("queue_id").as_int(1));
            d.description = jd.get("description").as_string();
            d.referer = jd.get("referer").as_string();
            d.cookies = jd.get("cookies").as_string();
            d.user_agent = jd.get("user_agent").as_string();
            d.auth_user = jd.get("auth_user").as_string();
            d.auth_pass = jd.get("auth_pass").as_string();
            d.etag = jd.get("etag").as_string();
            d.last_modified = jd.get("last_modified").as_string();
            d.total_size = jd.get("total_size").as_uint64(0);
            d.downloaded_size = jd.get("downloaded_size").as_uint64(0);
            d.resumable = jd.get("resumable").as_bool(false);
            d.is_hls = jd.get("is_hls").as_bool(false);
            d.is_media_page = jd.get("is_media_page").as_bool(false);
            d.media_format = jd.get("media_format").as_string();
            d.custom_filename = jd.get("custom_filename").as_bool(!d.filename.empty());
            d.hls_variant_index = static_cast<int>(jd.get("hls_variant_index").as_int(-1));
            d.status = static_cast<DownloadStatus>(jd.get("status").as_int(static_cast<int>(DownloadStatus::Paused)));
            // Any download that was mid-flight on crash/exit becomes Paused on reload
            if (d.status == DownloadStatus::Downloading || d.status == DownloadStatus::Probing) {
                d.status = DownloadStatus::Paused;
            }
            d.error_message = jd.get("error_message").as_string();
            d.max_connections = static_cast<int>(jd.get("max_connections").as_int(8));
            d.speed_limit_kbps = jd.get("speed_limit_kbps").as_uint64(0);
            d.completion_action = static_cast<CompletionAction>(jd.get("completion_action").as_int(0));
            d.show_complete_dialog = jd.get("show_complete_dialog").as_bool(true);
            d.created_at = jd.get("created_at").as_int(0);
            d.last_try_at = jd.get("last_try_at").as_int(0);

            if (jd.has("segments") && jd.get("segments").is_array()) {
                for (const auto& js : jd.get("segments").as_array()) {
                    SegmentState seg;
                    seg.id = static_cast<uint32_t>(js.get("id").as_int(0));
                    seg.start = js.get("start").as_uint64(0);
                    seg.end = js.get("end").as_uint64(0);
                    seg.downloaded = js.get("downloaded").as_uint64(0);
                    seg.status_text = js.get("status_text").as_string();
                    d.segments.push_back(std::move(seg));
                }
            }
            if (d.id >= out_state.next_download_id) {
                out_state.next_download_id = d.id + 1;
            }
            out_state.downloads.push_back(std::move(d));
        }
    }
    return true;
}

bool save_state_to_dir(const std::wstring& data_dir, const PersistedState& state) {
    ensure_directory_exists_w(data_dir);
    JsonValue root = JsonValue::make_object();
    root.set("version", 1);
    root.set("next_download_id", state.next_download_id);
    root.set("next_queue_id", state.next_queue_id);
    root.set("settings", serialize_settings(state.settings));

    JsonValue jqueues = JsonValue::make_array();
    for (const auto& q : state.queues) {
        JsonValue jq = JsonValue::make_object();
        jq.set("id", q.id);
        jq.set("name", q.name);
        jq.set("max_concurrent", q.max_concurrent);
        jq.set("schedule_enabled", q.schedule_enabled);
        jq.set("start_hour", q.start_hour);
        jq.set("start_minute", q.start_minute);
        jq.set("stop_enabled", q.stop_enabled);
        jq.set("stop_hour", q.stop_hour);
        jq.set("stop_minute", q.stop_minute);
        jq.set("on_complete_action", static_cast<int>(q.on_complete_action));
        JsonValue jids = JsonValue::make_array();
        for (uint64_t id : q.item_ids) jids.push_back(id);
        jq.set("item_ids", std::move(jids));
        jqueues.push_back(std::move(jq));
    }
    root.set("queues", std::move(jqueues));

    JsonValue jdls = JsonValue::make_array();
    for (const auto& d : state.downloads) {
        JsonValue jd = JsonValue::make_object();
        jd.set("id", d.id);
        jd.set("url", d.url);
        jd.set("final_url", d.final_url);
        jd.set("filename", d.filename);
        jd.set("save_dir", d.save_dir);
        jd.set("category", d.category);
        jd.set("queue_id", d.queue_id);
        jd.set("description", d.description);
        jd.set("referer", d.referer);
        jd.set("cookies", d.cookies);
        jd.set("user_agent", d.user_agent);
        jd.set("auth_user", d.auth_user);
        jd.set("auth_pass", d.auth_pass);
        jd.set("etag", d.etag);
        jd.set("last_modified", d.last_modified);
        jd.set("total_size", d.total_size);
        jd.set("downloaded_size", d.downloaded_size);
        jd.set("resumable", d.resumable);
        jd.set("is_hls", d.is_hls);
        jd.set("is_media_page", d.is_media_page);
        jd.set("media_format", d.media_format);
        jd.set("custom_filename", d.custom_filename);
        jd.set("hls_variant_index", d.hls_variant_index);
        jd.set("status", static_cast<int>(d.status));
        jd.set("error_message", d.error_message);
        jd.set("max_connections", d.max_connections);
        jd.set("speed_limit_kbps", d.speed_limit_kbps);
        jd.set("completion_action", static_cast<int>(d.completion_action));
        jd.set("show_complete_dialog", d.show_complete_dialog);
        jd.set("created_at", d.created_at);
        jd.set("last_try_at", d.last_try_at);

        JsonValue jsegs = JsonValue::make_array();
        for (const auto& seg : d.segments) {
            JsonValue js = JsonValue::make_object();
            js.set("id", seg.id);
            js.set("start", seg.start);
            js.set("end", seg.end);
            js.set("downloaded", seg.downloaded);
            js.set("status_text", seg.status_text);
            jsegs.push_back(std::move(js));
        }
        jd.set("segments", std::move(jsegs));
        jdls.push_back(std::move(jd));
    }
    root.set("downloads", std::move(jdls));

    return write_file_atomic_utf8(join_path_w(data_dir, L"state.json"), root.dump(2));
}

} // namespace opendm
