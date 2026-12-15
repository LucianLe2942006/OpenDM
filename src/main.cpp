#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <psapi.h>
#include <shellapi.h>

#include "common/i18n.h"
#include "common/json.h"
#include "common/utf8.h"
#include "common/version.h"
#include "engine/download_manager.h"
#include "ipc/pipe_server.h"
#include "ui/main_window.h"
#include "ui/resource.h"
#include "ui/theme.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace opendm;

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int nCmdShow) {
    // Enable PerMonitorV2 DPI awareness explicitly before any Win32/GDI object is created
    {
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        if (u32) {
            typedef BOOL (WINAPI* PFN_SetDpiCtx)(HANDLE);
            auto set_ctx = reinterpret_cast<PFN_SetDpiCtx>(
                reinterpret_cast<void*>(GetProcAddress(u32, "SetProcessDpiAwarenessContext")));
            if (!set_ctx || !set_ctx(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4)))) {
                HMODULE sh = LoadLibraryW(L"shcore.dll");
                bool ok = false;
                if (sh) {
                    typedef HRESULT (WINAPI* PFN_SetProcDpi)(int);
                    auto set_sh = reinterpret_cast<PFN_SetProcDpi>(
                        reinterpret_cast<void*>(GetProcAddress(sh, "SetProcessDpiAwareness")));
                    if (set_sh && SUCCEEDED(set_sh(2))) ok = true;
                    FreeLibrary(sh);
                }
                if (!ok) {
                    typedef BOOL (WINAPI* PFN_SetAware)(void);
                    auto set_old = reinterpret_cast<PFN_SetAware>(
                        reinterpret_cast<void*>(GetProcAddress(u32, "SetProcessDPIAware")));
                    if (set_old) set_old();
                }
            }
        }
    }

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool minimized = false;
    bool smoke_test = false;
    std::string cli_url;

    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (arg == L"--minimized") {
            minimized = true;
        } else if (arg == L"--smoke-test") {
            smoke_test = true;
        } else if (arg == L"--url" && i + 1 < argc) {
            cli_url = wide_to_utf8(argv[++i]);
        } else if (is_http_url(wide_to_utf8(arg))) {
            cli_url = wide_to_utf8(arg);
        }
    }
    if (argv) LocalFree(argv);

    HANDLE hMutex = smoke_test ? nullptr : CreateMutexW(nullptr, TRUE, L"Local\\OpenDM_SingleInstance_v1");
    if (!smoke_test && hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (!cli_url.empty()) {
            JsonValue req = JsonValue::make_object();
            req.set("action", "add_download");
            req.set("url", cli_url);
            req.set("auto_start", true);
            req.set("prompt_dialog", true);
            std::string resp;
            send_ipc_message(req.dump(), resp, 1500);
        } else {
            JsonValue req = JsonValue::make_object();
            req.set("action", "show_window");
            std::string resp;
            send_ipc_message(req.dump(), resp, 1000);
        }
        CloseHandle(hMutex);
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES | ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES | ICC_BAR_CLASSES};
    InitCommonControlsEx(&icc);

    std::wstring data_dir_override;
    if (smoke_test) {
        wchar_t tmp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp);
        data_dir_override = std::wstring(tmp) + L"OpenDM_SmokeTest";
        ensure_directory_exists_w(data_dir_override);
    }

    DownloadManager mgr(data_dir_override);
    mgr.initialize();
    {
        auto init_s = mgr.get_settings();
        set_language_code(init_s.language);
        ui::set_active_theme(init_s.theme_mode, init_s.liquid_glass);
    }

    ui::MainWindow win(mgr);
    if (!win.create(nCmdShow, minimized, smoke_test)) {
        mgr.shutdown();
        CoUninitialize();
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }

    std::wstring pipe_name = smoke_test ? L"\\\\.\\pipe\\OpenDM_IPC_SmokeTest" : std::wstring(kDefaultPipeName);
    PipeServer pipe([&](const std::string& raw_req) -> std::string {
        JsonValue req;
        std::string err;
        if (!JsonValue::parse(raw_req, req, &err) || !req.is_object()) {
            JsonValue r = JsonValue::make_object();
            r.set("ok", false);
            r.set("error", err.empty() ? "Invalid JSON" : err);
            return r.dump();
        }
        std::string action = req.get("action").as_string();
        if (action == "ping") {
            JsonValue r = JsonValue::make_object();
            r.set("ok", true);
            r.set("app", "OpenDM");
            r.set("version", OPENDM_VERSION_STR);
            return r.dump();
        }
        if (action == "show_window") {
            if (win.hwnd()) PostMessageW(win.hwnd(), WM_APP_IPC_SHOW_WINDOW, 0, 0);
            JsonValue r = JsonValue::make_object();
            r.set("ok", true);
            return r.dump();
        }
        if (action == "get_settings") {
            auto s = mgr.get_settings();
            JsonValue r = JsonValue::make_object();
            r.set("ok", true);
            r.set("excluded_sites", s.excluded_sites);
            r.set("intercepted_extensions", s.intercepted_extensions);
            return r.dump();
        }
        if (action == "add_download") {
            std::string url = req.get("url").as_string();
            if (!is_http_url(url)) {
                JsonValue r = JsonValue::make_object();
                r.set("ok", false);
                r.set("error", "Invalid URL");
                return r.dump();
            }
            auto* p = new ui::IpcAddDownloadPayload();
            p->req.url = url;
            p->req.filename = req.get("filename").as_string();
            p->req.referer = req.get("referer").as_string();
            p->req.cookies = req.get("cookies").as_string();
            p->req.user_agent = req.get("user_agent").as_string();
            p->req.is_hls = req.get("is_hls").as_bool(false);
            p->req.hls_variant_index = static_cast<int>(req.get("hls_variant_index").as_int(-1));
            p->req.is_media_page = req.get("is_media_page").as_bool(false);
            p->req.media_format = req.get("media_format").as_string();
            p->req.start_immediately = req.get("auto_start").as_bool(true);
            p->prompt_dialog = req.get("prompt_dialog").as_bool(true);

            if (!win.hwnd() || !PostMessageW(win.hwnd(), WM_APP_IPC_ADD_DOWNLOAD, 0, reinterpret_cast<LPARAM>(p))) {
                delete p;
            }
            JsonValue r = JsonValue::make_object();
            r.set("ok", true);
            return r.dump();
        }
        if (action == "add_batch" && req.get("urls").is_array()) {
            auto* p = new ui::IpcAddBatchPayload();
            p->referer = req.get("referer").as_string();
            p->cookies = req.get("cookies").as_string();
            for (const auto& u : req.get("urls").as_array()) {
                if (u.is_string()) p->urls.push_back(u.as_string());
            }
            if (!win.hwnd() || !PostMessageW(win.hwnd(), WM_APP_IPC_ADD_BATCH, 0, reinterpret_cast<LPARAM>(p))) {
                delete p;
            }
            JsonValue r = JsonValue::make_object();
            r.set("ok", true);
            return r.dump();
        }
        JsonValue r = JsonValue::make_object();
        r.set("ok", false);
        r.set("error", "Unknown action");
        return r.dump();
    }, pipe_name);
    pipe.start();

    if (!cli_url.empty() && !smoke_test) {
        auto* p = new ui::IpcAddDownloadPayload();
        p->req.url = cli_url;
        p->req.start_immediately = true;
        p->prompt_dialog = true;
        PostMessageW(win.hwnd(), WM_APP_IPC_ADD_DOWNLOAD, 0, reinterpret_cast<LPARAM>(p));
    }

    if (smoke_test) {
        std::string ping_resp;
        bool ipc_ok = send_ipc_message("{\"action\":\"ping\"}", ping_resp, 2000, pipe_name);

        PROCESS_MEMORY_COUNTERS pmc{};
        double ws_mb = 0.0;
        if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
            ws_mb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
        }

        // Pump pending UI messages briefly and close cleanly
        MSG msg{};
        ULONGLONG t0 = GetTickCount64();
        while (GetTickCount64() - t0 < 150) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(15);
        }
        DestroyWindow(win.hwnd());
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        pipe.stop();
        mgr.shutdown();
        CoUninitialize();

        std::printf("SMOKE_TEST_OK ipc=%s working_set_mb=%.2f\n", ipc_ok ? "ok" : "fail", ws_mb);
        std::fflush(stdout);
        return ipc_ok ? 0 : 2;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000)) {
            if (msg.wParam == 'N') {
                SendMessageW(win.hwnd(), WM_COMMAND, IDM_TASKS_ADD_URL, 0);
                continue;
            }
            if (msg.wParam == 'F') {
                SendMessageW(win.hwnd(), WM_COMMAND, IDM_VIEW_FOCUS_SEARCH, 0);
                continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    pipe.stop();
    mgr.shutdown();
    CoUninitialize();
    if (hMutex) CloseHandle(hMutex);
    return static_cast<int>(msg.wParam);
}
