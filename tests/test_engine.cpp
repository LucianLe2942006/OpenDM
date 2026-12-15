#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../src/common/format.h"
#include "../src/common/hash.h"
#include "../src/common/i18n.h"
#include "../src/common/json.h"
#include "../src/common/utf8.h"
#include "../src/engine/download_manager.h"
#include "../src/engine/media_downloader.h"
#include "../src/engine/site_grabber.h"
#include "../src/ipc/pipe_server.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace opendm;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__);                 \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

static bool wait_for_status(DownloadManager& mgr, uint64_t id, DownloadStatus target, int timeout_ms) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        DownloadItem item;
        if (mgr.get_download(id, item)) {
            if (item.status == target) return true;
            if (item.status == DownloadStatus::Error && target != DownloadStatus::Error) {
                std::fprintf(stderr, "Download %llu errored: %s\n",
                             static_cast<unsigned long long>(id), item.error_message.c_str());
                return false;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return false;
}

static bool test_native_host_binary(const std::wstring& host_exe, const std::wstring& pipe_name) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE in_r = nullptr, in_w = nullptr;
    HANDLE out_r = nullptr, out_w = nullptr;
    if (!CreatePipe(&in_r, &in_w, &sa, 0) || !CreatePipe(&out_r, &out_w, &sa, 0)) {
        return false;
    }
    SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in_r;
    si.hStdOutput = out_w;
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + host_exe + L"\"";
    SetEnvironmentVariableW(L"OPENDM_IPC_PIPE", pipe_name.c_str());
    BOOL ok = CreateProcessW(host_exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    SetEnvironmentVariableW(L"OPENDM_IPC_PIPE", nullptr);
    CloseHandle(in_r);
    CloseHandle(out_w);
    if (!ok) {
        CloseHandle(in_w);
        CloseHandle(out_r);
        return false;
    }

    std::string req = "{\"action\":\"ping\"}";
    uint32_t len = static_cast<uint32_t>(req.size());
    uint8_t hdr[4] = {
        static_cast<uint8_t>(len & 0xFF),
        static_cast<uint8_t>((len >> 8) & 0xFF),
        static_cast<uint8_t>((len >> 16) & 0xFF),
        static_cast<uint8_t>((len >> 24) & 0xFF)
    };
    DWORD wr = 0;
    WriteFile(in_w, hdr, 4, &wr, nullptr);
    WriteFile(in_w, req.data(), len, &wr, nullptr);
    CloseHandle(in_w); // EOF after one message

    uint8_t rhdr[4]{};
    DWORD rd = 0;
    bool read_ok = ReadFile(out_r, rhdr, 4, &rd, nullptr) && rd == 4;
    uint32_t rlen = static_cast<uint32_t>(rhdr[0]) | (static_cast<uint32_t>(rhdr[1]) << 8) |
                    (static_cast<uint32_t>(rhdr[2]) << 16) | (static_cast<uint32_t>(rhdr[3]) << 24);
    std::string resp;
    if (read_ok && rlen > 0 && rlen < 65536) {
        resp.resize(rlen);
        size_t got = 0;
        while (got < rlen) {
            DWORD chunk = 0;
            if (!ReadFile(out_r, resp.data() + got, static_cast<DWORD>(rlen - got), &chunk, nullptr) || chunk == 0) {
                break;
            }
            got += chunk;
        }
        read_ok = (got == rlen);
    }
    CloseHandle(out_r);
    WaitForSingleObject(pi.hProcess, 5000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    JsonValue j;
    return read_ok && JsonValue::parse(resp, j) && j.get("ok").as_bool(false) && j.get("pong").as_bool(false);
}

int main(int argc, char** argv) {
    if (argc >= 3 && std::string(argv[1]).rfind("--test-live-media=", 0) == 0) {
        std::string url = std::string(argv[1]).substr(18);
        std::wstring out_dir = utf8_to_wide(argv[2]);
        std::string fmt = (argc >= 4) ? argv[3] : "360p";
        ensure_directory_exists_w(out_dir);
        std::wstring st_dir = join_path_w(out_dir, L"state");
        std::wstring dl_dir = join_path_w(out_dir, L"dl");
        ensure_directory_exists_w(st_dir);
        ensure_directory_exists_w(dl_dir);

        DownloadManager mgr(st_dir);
        mgr.initialize();
        AddDownloadRequest req;
        req.url = url;
        req.save_dir = wide_to_utf8(dl_dir);
        req.is_media_page = true;
        req.media_format = fmt;
        req.max_connections = 8;
        req.start_immediately = true;
        uint64_t id = mgr.add_download(req);

        size_t peak_segments = 0;
        double peak_speed_bps = 0.0;
        bool ok = false;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(240000);
        DownloadItem item;
        while (std::chrono::steady_clock::now() < deadline) {
            if (mgr.get_download(id, item)) {
                peak_segments = std::max(peak_segments, item.segments.size());
                peak_speed_bps = std::max(peak_speed_bps, item.current_speed_bps);
                if (item.status == DownloadStatus::Completed) {
                    ok = true;
                    break;
                }
                if (item.status == DownloadStatus::Error) {
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        }
        mgr.shutdown();
        if (!ok || peak_segments < 4) {
            std::fprintf(stderr, "LIVE_MEDIA_FAIL ok=%d peak_segments=%zu err=%s\n",
                         ok ? 1 : 0, peak_segments, item.error_message.c_str());
            return 1;
        }
        std::printf("LIVE_MEDIA_OK file=%s size=%llu peak_segments=%zu peak_speed_mbps=%.2f save_dir=%s\n",
                    item.filename.c_str(),
                    static_cast<unsigned long long>(item.total_size),
                    peak_segments,
                    peak_speed_bps / (1024.0 * 1024.0),
                    item.save_dir.c_str());
        return 0;
    }

    if (argc < 8) {
        std::fprintf(stderr, "Usage: OpenDMTests <base_url> <multi_sha> <slow_sha> <norange_sha> <hls_sha> <work_dir> <host_exe>\n");
        return 2;
    }

    std::string base_url = argv[1];
    std::string sha_multi = argv[2];
    std::string sha_slow = argv[3];
    std::string sha_norange = argv[4];
    std::string sha_hls = argv[5];
    std::wstring work_dir = utf8_to_wide(argv[6]);
    std::wstring host_exe = utf8_to_wide(argv[7]);

    ensure_directory_exists_w(work_dir);
    std::wstring data_dir = join_path_w(work_dir, L"state");
    std::wstring dl_dir = join_path_w(work_dir, L"downloads");
    ensure_directory_exists_w(data_dir);
    ensure_directory_exists_w(dl_dir);

    // 1. Common utilities tests (JSON, UTF-8 sanitize, batch wildcard, EF2)
    {
        JsonValue obj = JsonValue::make_object();
        obj.set("k", "hello \"world\"\n");
        obj.set("n", 42);
        JsonValue parsed;
        CHECK(JsonValue::parse(obj.dump(), parsed), "JSON round-trip parse");
        CHECK(parsed.get("k").as_string() == "hello \"world\"\n", "JSON string round-trip");
        CHECK(parsed.get("n").as_int() == 42, "JSON int round-trip");

        CHECK(sanitize_filename("../../evil:file?.zip") == "evil_file_.zip", "sanitize_filename traversal/chars");
        auto batch = expand_batch_url("https://h/f_[01-03]_[a-b].zip");
        CHECK(batch.size() == 6 && batch[0] == "https://h/f_01_a.zip" && batch[5] == "https://h/f_03_b.zip",
              "batch wildcard expansion");

        DownloadItem dummy;
        dummy.url = "https://h/a.zip";
        dummy.filename = "a.zip";
        auto entries = parse_url_list_text(export_downloads_to_ef2({dummy}));
        CHECK(entries.size() == 1 && entries[0].url == "https://h/a.zip" && entries[0].filename == "a.zip",
              "EF2 export/parse round-trip");

        // i18n checks (English <-> Vietnamese)
        set_language_code("vi");
        CHECK(current_language() == Lang::Vi && std::string(current_language_code()) == "vi", "i18n switch to vi");
        CHECK(std::string(tr("Add URL", "Thêm URL")) == "Thêm URL", "i18n tr Vietnamese");
        CHECK(std::string(status_to_localized_string(DownloadStatus::Completed)) == "Hoàn tất", "i18n status Vietnamese");
        CHECK(category_to_localized_label("Compressed") == "Tệp nén", "i18n category Vietnamese");
        set_language_code("en");
        CHECK(current_language() == Lang::En && std::string(tr("Add URL", "Thêm URL")) == "Add URL", "i18n revert to en");

        // Settings persistence for language / theme_mode / liquid_glass
        std::wstring cfg_dir = join_path_w(work_dir, L"cfg_test");
        ensure_directory_exists_w(cfg_dir);
        {
            DownloadManager m1(cfg_dir);
            m1.initialize();
            auto s1 = m1.get_settings();
            s1.language = "vi";
            s1.theme_mode = ThemeMode::Dark;
            s1.liquid_glass = false;
            m1.update_settings(s1);
            m1.shutdown();
        }
        {
            DownloadManager m2(cfg_dir);
            m2.initialize();
            auto s2 = m2.get_settings();
            CHECK(s2.language == "vi" && s2.theme_mode == ThemeMode::Dark && !s2.liquid_glass,
                  "AppSettings i18n/theme/liquid_glass round-trip");
            m2.shutdown();
        }

        std::printf("[PASS] Common utilities (JSON, sanitize, batch, EF2, i18n, theme persistence)\n");
    }

    // 2. Multi-segment download + dynamic splitting + Content-Disposition + SHA-256
    {
        DownloadManager mgr(data_dir);
        mgr.initialize();
        AddDownloadRequest req;
        req.url = base_url + "/files/multi.bin";
        req.save_dir = wide_to_utf8(dl_dir);
        req.max_connections = 4;
        req.start_immediately = true;
        uint64_t id = mgr.add_download(req);

        CHECK(wait_for_status(mgr, id, DownloadStatus::Completed, 20000), "multi.bin completion");
        DownloadItem item;
        CHECK(mgr.get_download(id, item), "multi.bin item lookup");
        CHECK(item.segments.size() >= 4, "multi.bin used >= 4 segments");
        CHECK(item.filename == "custom_multi.bin", "Content-Disposition filename detected");

        std::string actual_sha = compute_file_hash(join_path_w(dl_dir, utf8_to_wide(item.filename)), HashAlgo::SHA256);
        CHECK(actual_sha == sha_multi, "multi.bin SHA-256 mismatch");
        mgr.shutdown();
        std::printf("[PASS] Multi-segment download + SHA-256 (%zu segments)\n", item.segments.size());
    }

    // 3. Pause / Resume persistence across DownloadManager restart
    uint64_t slow_id = 0;
    {
        DownloadManager mgr(data_dir);
        mgr.initialize();
        AddDownloadRequest req;
        req.url = base_url + "/files/slow.bin";
        req.filename = "slow_test.bin";
        req.save_dir = wide_to_utf8(dl_dir);
        req.max_connections = 4;
        req.start_immediately = true;
        slow_id = mgr.add_download(req);

        // Wait until some bytes are downloaded, then pause
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (std::chrono::steady_clock::now() < deadline) {
            DownloadItem cur;
            if (mgr.get_download(slow_id, cur) && cur.downloaded_size >= 64 * 1024) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        CHECK(mgr.pause_download(slow_id, true), "pause slow.bin");
        DownloadItem paused;
        CHECK(mgr.get_download(slow_id, paused) && paused.downloaded_size > 0 && paused.status == DownloadStatus::Paused,
              "slow.bin paused with partial progress");
        mgr.shutdown();
    }
    {
        DownloadManager mgr2(data_dir);
        mgr2.initialize();
        CHECK(mgr2.start_download(slow_id), "resume slow.bin after restart");
        CHECK(wait_for_status(mgr2, slow_id, DownloadStatus::Completed, 30000), "slow.bin completion after resume");
        DownloadItem done;
        CHECK(mgr2.get_download(slow_id, done), "slow.bin lookup");
        std::string actual_sha = compute_file_hash(join_path_w(dl_dir, utf8_to_wide(done.filename)), HashAlgo::SHA256);
        CHECK(actual_sha == sha_slow, "slow.bin SHA-256 mismatch after pause/resume");
        mgr2.shutdown();
        std::printf("[PASS] Pause/Resume persistence across restart + SHA-256\n");
    }

    // 4. Non-Range single-stream fallback
    {
        DownloadManager mgr(data_dir);
        mgr.initialize();
        AddDownloadRequest req;
        req.url = base_url + "/files/no_range.bin";
        req.filename = "no_range.bin";
        req.save_dir = wide_to_utf8(dl_dir);
        req.max_connections = 8;
        req.start_immediately = true;
        uint64_t id = mgr.add_download(req);

        CHECK(wait_for_status(mgr, id, DownloadStatus::Completed, 15000), "no_range.bin completion");
        DownloadItem item;
        CHECK(mgr.get_download(id, item) && item.segments.size() == 1, "no_range.bin fell back to 1 segment");
        std::string actual_sha = compute_file_hash(join_path_w(dl_dir, utf8_to_wide(item.filename)), HashAlgo::SHA256);
        CHECK(actual_sha == sha_norange, "no_range.bin SHA-256 mismatch");
        mgr.shutdown();
        std::printf("[PASS] Non-Range single-stream fallback + SHA-256\n");
    }

    // 5. Rate limiter test (512 KB/s cap on 512 KB file should take >= ~0.6s)
    {
        DownloadManager mgr(data_dir);
        mgr.initialize();
        mgr.set_global_speed_limit(true, 512);
        auto t0 = std::chrono::steady_clock::now();
        AddDownloadRequest req;
        req.url = base_url + "/files/no_range.bin";
        req.filename = "limited.bin";
        req.save_dir = wide_to_utf8(dl_dir);
        req.start_immediately = true;
        uint64_t id = mgr.add_download(req);
        CHECK(wait_for_status(mgr, id, DownloadStatus::Completed, 15000), "limited.bin completion");
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        CHECK(ms >= 400, "speed limiter enforced pacing");
        mgr.set_global_speed_limit(false, 0);
        mgr.shutdown();
        std::printf("[PASS] Speed limiter enforced (%lld ms for 512 KB @ 512 KB/s)\n", static_cast<long long>(ms));
    }

    // 6. HLS M3U8 Master + AES-128-CBC decryption + assembly
    {
        DownloadManager mgr(data_dir);
        mgr.initialize();
        AddDownloadRequest req;
        req.url = base_url + "/hls/master.m3u8";
        req.filename = "video_test.ts";
        req.save_dir = wide_to_utf8(dl_dir);
        req.is_hls = true;
        req.start_immediately = true;
        uint64_t id = mgr.add_download(req);

        CHECK(wait_for_status(mgr, id, DownloadStatus::Completed, 20000), "HLS AES-128 completion");
        DownloadItem item;
        CHECK(mgr.get_download(id, item), "HLS lookup");
        std::string actual_sha = compute_file_hash(join_path_w(dl_dir, utf8_to_wide(item.filename)), HashAlgo::SHA256);
        CHECK(actual_sha == sha_hls, "HLS decrypted output SHA-256 mismatch");
        mgr.shutdown();
        std::printf("[PASS] HLS Master + AES-128-CBC decrypt & assemble + SHA-256\n");
    }

    // 7. Site Grabber crawl (depth=2, same domain only)
    {
        GrabberOptions go;
        go.start_url = base_url + "/site/index.html";
        go.max_depth = 2;
        go.same_domain_only = true;
        go.filter = GrabberFilter::All;
        std::atomic<bool> cancel{false};
        auto res = SiteGrabber::crawl(go, make_default_settings(), cancel);
        bool has_pic = false, has_doc = false, has_zip = false, has_ext = false;
        for (const auto& r : res) {
            if (r.filename == "pic.png") has_pic = true;
            if (r.filename == "doc.pdf") has_doc = true;
            if (r.filename == "archive.zip") has_zip = true;
            if (r.url.find("external.invalid") != std::string::npos) has_ext = true;
        }
        CHECK(has_pic && has_doc && has_zip && !has_ext, "SiteGrabber depth-2 same-domain crawl");
        std::printf("[PASS] SiteGrabber depth-2 same-domain crawl (%zu resources)\n", res.size());
    }

    // 8. Named Pipe IPC + OpenDMHost.exe binary Native Messaging framing
    {
        std::wstring test_pipe = L"\\\\.\\pipe\\OpenDM_IPC_Test_" + std::to_wstring(GetCurrentProcessId());
        PipeServer pipe([](const std::string& req) -> std::string {
            JsonValue j;
            if (JsonValue::parse(req, j) && j.get("action").as_string() == "ping") {
                return "{\"ok\":true,\"pong\":true}";
            }
            return "{\"ok\":false}";
        }, test_pipe);
        pipe.start();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        std::string direct_resp;
        CHECK(send_ipc_message("{\"action\":\"ping\"}", direct_resp, 2000, test_pipe), "Direct PipeServer ping");
        CHECK(test_native_host_binary(host_exe, test_pipe), "OpenDMHost.exe native messaging framing");
        pipe.stop();
        std::printf("[PASS] Named Pipe IPC + OpenDMHost.exe Native Messaging\n");
    }

    // 9. MediaDownloader URL detection, format selector & yt-dlp progress parser
    {
        CHECK(is_media_page_url("https://www.youtube.com/watch?v=6id0-wXoPDs"), "YouTube watch detection");
        CHECK(is_media_page_url("https://youtu.be/6id0-wXoPDs"), "youtu.be detection");
        CHECK(is_media_page_url("https://www.youtube.com/shorts/abcdefghijk"), "YouTube shorts detection");
        CHECK(is_media_page_url("https://www.tiktok.com/@user/video/123456"), "TikTok detection");
        CHECK(is_media_page_url("https://www.facebook.com/reel/123456"), "Facebook reel detection");
        CHECK(!is_media_page_url("https://example.com/archive.zip"), "Normal archive not treated as media page");

        std::string f1080 = build_ytdlp_format_selector("1080p", true);
        CHECK(f1080.find("height<=1080") != std::string::npos && f1080.find("+bestaudio") != std::string::npos, "1080p mux selector");
        std::string fmp3 = build_ytdlp_format_selector("audio_mp3", true);
        CHECK(fmp3.find("bestaudio") != std::string::npos, "MP3 audio selector");

        uint64_t dl = 0, tot = 0;
        double spd = 0.0;
        int64_t eta = -1;
        CHECK(parse_ytdlp_progress_line("OPENDM_PROG|1048576|NA|4194304|524288.0|6", dl, tot, spd, eta), "Parse yt-dlp progress");
        CHECK(dl == 1048576 && tot == 4194304 && spd > 500000.0 && eta == 6, "Parsed yt-dlp values");

        const std::string yt_json =
            "{\"title\":\"Test Video\",\"requested_formats\":["
            "{\"url\":\"https://rr1.googlevideo.com/v\",\"ext\":\"mp4\",\"protocol\":\"https\","
            "\"filesize\":100000000,\"downloader_options\":{\"http_chunk_size\":10485760},"
            "\"http_headers\":{\"User-Agent\":\"OpenDM-UA/2\",\"Referer\":\"https://www.youtube.com/\"}},"
            "{\"url\":\"https://rr1.googlevideo.com/a\",\"ext\":\"m4a\",\"protocol\":\"https\","
            "\"filesize_approx\":12000000,\"http_headers\":{\"User-Agent\":\"OpenDM-UA/2\"}}]}";
        ResolvedMediaInfo rmi = parse_ytdlp_stream_json(yt_json, true, "best");
        CHECK(rmi.ok && rmi.can_multiconn && rmi.title == "Test Video" && rmi.streams.size() == 2,
              "Parse 2-stream direct HTTPS JSON");
        CHECK(rmi.streams[0].filesize == 100000000 && rmi.streams[0].http_chunk_size == 10485760 &&
              rmi.streams[0].user_agent == "OpenDM-UA/2" && rmi.streams[1].filesize == 12000000,
              "Parsed stream metadata & headers");

        const std::string hls_json =
            "{\"title\":\"HLS Stream\",\"url\":\"https://cdn.example/master.m3u8\",\"ext\":\"mp4\",\"protocol\":\"m3u8_native\"}";
        ResolvedMediaInfo hls_rmi = parse_ytdlp_stream_json(hls_json, true, "best");
        CHECK(hls_rmi.ok && !hls_rmi.can_multiconn, "Non-HTTPS protocol triggers fallback");

        std::printf("[PASS] MediaDownloader URL detector, format selector & stream JSON parser\n");
    }

    // 10. Chunked unknown-size transfer + Content-Type extension inference (no infinite retry loop)
    {
        std::wstring st_dir = join_path_w(work_dir, L"state_chunked");
        ensure_directory_exists_w(st_dir);
        DownloadManager mgr(st_dir);
        mgr.initialize();

        AddDownloadRequest req;
        req.url = base_url + "/chunked";
        req.save_dir = wide_to_utf8(dl_dir);
        req.max_connections = 8;
        req.start_immediately = true;
        uint64_t id = mgr.add_download(req);

        CHECK(wait_for_status(mgr, id, DownloadStatus::Completed, 15000), "Chunked unknown-size completion");
        DownloadItem item;
        CHECK(mgr.get_download(id, item), "Chunked item lookup");
        CHECK(item.total_size == 512ULL * 1024ULL, "Chunked exact final size mismatch");
        CHECK(get_file_extension_upper(item.filename) == "JPG", "Content-Type image/jpeg extension inference");
        std::string actual_sha = compute_file_hash(join_path_w(dl_dir, utf8_to_wide(item.filename)), HashAlgo::SHA256);
        CHECK(actual_sha == sha_norange, "Chunked output SHA-256 mismatch");
        mgr.shutdown();
        std::printf("[PASS] Chunked unknown-size download + image/jpeg extension + SHA-256\n");
    }

    // 11. Host patterns, site logins, host connection limits, duplicate detection & settings persistence
    {
        CHECK(host_matches_pattern("cdn.example.com", "example.com"), "Subdomain matches bare domain");
        CHECK(host_matches_pattern("example.com", "*.example.com"), "Wildcard subdomain matches apex");
        CHECK(host_matches_pattern("dl1.cdn.example.com", "*cdn*"), "Wildcard substring match");
        CHECK(!host_matches_pattern("notexample.com", "example.com"), "Suffix boundary check");

        std::wstring st_dir = join_path_w(work_dir, L"state_parity");
        ensure_directory_exists_w(st_dir);

        PersistedState ps;
        ps.settings = make_default_settings();
        ps.settings.default_connections = 16;
        ps.settings.duplicate_policy = DuplicatePolicy::AutoRename;
        ps.settings.antivirus_path = "C:\\Program Files\\Scanner\\scan.exe";
        ps.settings.antivirus_args = "--scan \"%f\"";
        ps.settings.site_logins.push_back({"*.secure.local", "alice", "s3cr3t"});
        ps.settings.host_connection_rules.push_back({"slow.local", 2});
        CHECK(save_state_to_dir(st_dir, ps), "Save extended settings");

        PersistedState loaded;
        CHECK(load_state_from_dir(st_dir, loaded), "Load extended settings");
        CHECK(loaded.settings.duplicate_policy == DuplicatePolicy::AutoRename, "Duplicate policy round-trip");
        CHECK(loaded.settings.antivirus_path == ps.settings.antivirus_path, "Antivirus path round-trip");
        CHECK(loaded.settings.antivirus_args == ps.settings.antivirus_args, "Antivirus args round-trip");
        CHECK(loaded.settings.site_logins.size() == 1 && loaded.settings.site_logins[0].username == "alice",
              "Site logins round-trip");
        CHECK(loaded.settings.host_connection_rules.size() == 1 &&
              loaded.settings.host_connection_rules[0].max_connections == 2,
              "Host connection rules round-trip");

        const SiteLoginRule* lr = find_site_login("https://files.secure.local/a.zip", loaded.settings.site_logins);
        CHECK(lr != nullptr && lr->password == "s3cr3t", "find_site_login lookup");
        CHECK(resolve_max_connections_for_url("https://dl.slow.local/file.bin", loaded.settings) == 2,
              "Host connection cap applied");
        CHECK(resolve_max_connections_for_url("https://fast.local/file.bin", loaded.settings) == 16,
              "Default connection count applied");

        DownloadManager mgr(st_dir);
        mgr.initialize();
        AddDownloadRequest r1;
        r1.url = "https://files.secure.local/archive.zip";
        r1.save_dir = wide_to_utf8(dl_dir);
        r1.start_immediately = false;
        uint64_t id1 = mgr.add_download(r1);

        DownloadItem got1;
        CHECK(mgr.get_download(id1, got1), "Get download after site login add");
        CHECK(got1.auth_user == "alice" && got1.auth_pass == "s3cr3t", "Auto-applied site login credentials");

        AddDownloadRequest r2;
        r2.url = "https://dl.slow.local/big.iso";
        r2.save_dir = wide_to_utf8(dl_dir);
        r2.start_immediately = false;
        uint64_t id2 = mgr.add_download(r2);
        DownloadItem got2;
        CHECK(mgr.get_download(id2, got2) && got2.max_connections == 2, "Auto-applied host connection cap");

        DownloadItem dup;
        CHECK(mgr.find_duplicate_by_url("  https://dl.slow.local/big.iso  ", dup) && dup.id == id2,
              "find_duplicate_by_url lookup");

        // Format-aware media duplicate checks (MP4 vs MP3 from same video page)
        AddDownloadRequest r_mp4;
        r_mp4.url = "https://www.youtube.com/watch?v=6id0-wXoPDs";
        r_mp4.save_dir = wide_to_utf8(dl_dir);
        r_mp4.is_media_page = true;
        r_mp4.media_format = "1080p";
        r_mp4.start_immediately = false;
        uint64_t id_mp4 = mgr.add_download(r_mp4);

        AddDownloadRequest r_mp3 = r_mp4;
        r_mp3.media_format = "audio_mp3";
        DownloadItem dup_media;
        CHECK(!mgr.find_duplicate_request(r_mp3, dup_media),
              "Different media format (MP3 vs 1080p) is not a duplicate");
        CHECK(mgr.find_duplicate_request(r_mp4, dup_media) && dup_media.id == id_mp4,
              "Same media format (1080p vs 1080p) is a duplicate");

        // Variant-aware HLS duplicate checks
        AddDownloadRequest r_hls0;
        r_hls0.url = "https://cdn.example/master.m3u8";
        r_hls0.save_dir = wide_to_utf8(dl_dir);
        r_hls0.is_hls = true;
        r_hls0.hls_variant_index = 0;
        r_hls0.start_immediately = false;
        mgr.add_download(r_hls0);

        AddDownloadRequest r_hls1 = r_hls0;
        r_hls1.hls_variant_index = 1;
        DownloadItem dup_hls;
        CHECK(!mgr.find_duplicate_request(r_hls1, dup_hls),
              "Different HLS variant is not a duplicate");
        r_hls1.hls_variant_index = 0;
        CHECK(mgr.find_duplicate_request(r_hls1, dup_hls),
              "Same HLS variant is a duplicate");

        mgr.shutdown();
        std::printf("[PASS] Host patterns, site logins, host connection limits & duplicate detection\n");
    }

    // 12. Regression tests for immediate pause, cancel, and error notify() paths (no recursive-mutex crash)
    {
        std::wstring reg_state = join_path_w(work_dir, L"reg_pause_cancel");
        ensure_directory_exists_w(reg_state);
        DownloadManager mgr(reg_state);
        mgr.initialize();

        // 12a. Pause active slow download immediately, then cancel (as_pause = false)
        AddDownloadRequest r_slow;
        r_slow.url = base_url + "/files/slow.bin";
        r_slow.filename = "cancel_pause_test.bin";
        r_slow.save_dir = wide_to_utf8(dl_dir);
        r_slow.max_connections = 4;
        r_slow.start_immediately = true;
        uint64_t id_slow = mgr.add_download(r_slow);
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        CHECK(mgr.pause_download(id_slow, true), "Immediate pause during probing/active transfer succeeds");
        DownloadItem paused_it;
        CHECK(mgr.get_download(id_slow, paused_it) &&
                  (paused_it.status == DownloadStatus::Paused || paused_it.status == DownloadStatus::Completed),
              "Item status updated to Paused after pause_download(..., true)");

        if (paused_it.status != DownloadStatus::Completed) {
            CHECK(mgr.start_download(id_slow), "Restart after immediate pause");
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            CHECK(mgr.pause_download(id_slow, false), "Cancel active transfer (as_pause=false)");
            DownloadItem stopped_it;
            CHECK(mgr.get_download(id_slow, stopped_it) &&
                      (stopped_it.status == DownloadStatus::Stopped || stopped_it.status == DownloadStatus::Completed),
                  "Item status became Stopped on cancel");
        }

        // 12b. Cancel a queued (not yet started) item
        AddDownloadRequest r_q;
        r_q.url = base_url + "/files/multi.bin";
        r_q.filename = "queued_cancel.bin";
        r_q.save_dir = wide_to_utf8(dl_dir);
        r_q.start_immediately = false;
        uint64_t id_q = mgr.add_download(r_q);
        CHECK(mgr.pause_download(id_q, false), "Cancel queued item succeeds");
        DownloadItem q_it;
        CHECK(mgr.get_download(id_q, q_it) && q_it.status == DownloadStatus::Stopped, "Queued item became Stopped");

        // 12c. Probe error paths in DownloadTask & HlsDownloader must notify cleanly without mutex deadlock/abort
        AddDownloadRequest r_err;
        r_err.url = base_url + "/does_not_exist_404.bin";
        r_err.filename = "err404.bin";
        r_err.save_dir = wide_to_utf8(dl_dir);
        r_err.start_immediately = true;
        uint64_t id_err = mgr.add_download(r_err);
        CHECK(wait_for_status(mgr, id_err, DownloadStatus::Error, 10000),
              "DownloadTask probe failure transitions cleanly to Error");

        AddDownloadRequest r_hls_err;
        r_hls_err.url = base_url + "/does_not_exist_master.m3u8";
        r_hls_err.filename = "err_hls.ts";
        r_hls_err.save_dir = wide_to_utf8(dl_dir);
        r_hls_err.is_hls = true;
        r_hls_err.start_immediately = true;
        uint64_t id_hls_err = mgr.add_download(r_hls_err);
        CHECK(wait_for_status(mgr, id_hls_err, DownloadStatus::Error, 10000),
              "HlsDownloader playlist failure transitions cleanly to Error");

        mgr.shutdown();
        std::printf("[PASS] Regression checks for pause/cancel & error notify() safety\n");
    }

    std::printf("ALL_TESTS_PASSED\n");
    return 0;
}
