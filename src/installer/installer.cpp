#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "installer_res.h"
#include "../common/browser_integration.h"
#include "../common/i18n.h"
#include "../common/utf8.h"
#include "../common/version.h"
#include "../ui/theme.h"
#include "../ui/ui_helpers.h"

namespace opendm::installer {

using namespace opendm::ui;

namespace {

constexpr UINT WM_INSTALL_PROGRESS = WM_APP + 201;
constexpr UINT WM_INSTALL_DONE     = WM_APP + 202;

#ifdef _WIN64
constexpr const char* kArchLabel = "x64 (64-bit)";
#else
constexpr const char* kArchLabel = "x86 (32-bit Pentium 4+)";
#endif

struct InstallConfig {
    std::wstring install_dir;
    bool create_desktop_shortcut = true;
    bool create_start_menu = true;
    bool register_browser_host = true;
    bool launch_at_startup = false;
    bool launch_after_install = true;
    std::string chrome_store_id = kOpenDMChromeStoreId;
    std::string edge_store_id = kOpenDMEdgeStoreId;
};

struct ExistingInstallInfo {
    bool found = false;
    std::wstring dir;
    std::string version;
};

struct InstallerState {
    HWND hwnd = nullptr;
    HICON app_icon = nullptr;
    InstallConfig cfg;
    bool existing_found = false;
    std::string existing_version;
    int page = 0; // 0=options, 1=installing, 2=done

    // Header / lang toggle
    HWND btn_lang = nullptr;

    // Page 0 controls
    HWND lbl_dir = nullptr;
    HWND ed_dir = nullptr;
    HWND btn_browse = nullptr;
    HWND chk_desktop = nullptr;
    HWND chk_startmenu = nullptr;
    HWND chk_browser = nullptr;
    HWND chk_startup = nullptr;
    HWND chk_launch = nullptr;
    HWND lbl_note = nullptr;
    HWND btn_uninstall = nullptr;
    HWND btn_install = nullptr;
    HWND btn_cancel = nullptr;

    // Page 1 controls
    HWND lbl_progress = nullptr;
    HWND prog_bar = nullptr;

    // Page 2 controls
    HWND lbl_done_title = nullptr;
    HWND grp_ext = nullptr;
    HWND lbl_ext_guide = nullptr;
    HWND btn_browser[3] = {nullptr, nullptr, nullptr};
    HWND ed_ext_path = nullptr;
    HWND btn_open_ext = nullptr;
    HWND btn_copy_ext = nullptr;
    HWND lbl_copy_status = nullptr;
    HWND btn_finish = nullptr;
    std::vector<DetectedBrowser> browsers;

    bool install_succeeded = false;
    std::string install_error;
    bool close_app = false;
};

bool iequals_w(const std::wstring& a, const wchar_t* b) {
    return _wcsicmp(a.c_str(), b) == 0;
}

bool starts_with_icase_w(const std::wstring& s, const std::wstring& prefix) {
    if (prefix.empty() || s.size() < prefix.size()) return false;
    return _wcsnicmp(s.c_str(), prefix.c_str(), prefix.size()) == 0;
}

std::wstring get_self_exe_path_w() {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    return std::wstring(buf, n);
}

std::wstring get_parent_dir_w(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"" : path.substr(0, pos);
}

std::wstring get_basename_w(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? path : path.substr(pos + 1);
}

std::wstring get_default_install_dir_w() {
    wchar_t local_app[MAX_PATH * 2]{};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", local_app, MAX_PATH * 2) > 0) {
        return join_path_w(join_path_w(local_app, L"Programs"), L"OpenDM");
    }
    return L"C:\\OpenDM";
}

std::wstring get_desktop_dir_w() {
    wchar_t buf[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, SHGFP_TYPE_CURRENT, buf))) {
        return buf;
    }
    return L"";
}

std::wstring get_start_menu_programs_dir_w() {
    wchar_t buf[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, SHGFP_TYPE_CURRENT, buf))) {
        return buf;
    }
    return L"";
}

void detect_initial_language() {
    LANGID lang = GetUserDefaultUILanguage();
    if (PRIMARYLANGID(lang) == LANG_VIETNAMESE) {
        set_language(Lang::Vi);
    } else {
        set_language(Lang::En);
    }
}

void enable_per_monitor_dpi() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using FnSetDpiCtx = BOOL(WINAPI*)(HANDLE);
        auto fn = reinterpret_cast<FnSetDpiCtx>(
            reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
        if (fn && fn(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)))) {
            return;
        }
    }
    HMODULE shcore = LoadLibraryW(L"shcore.dll");
    if (shcore) {
        using FnSetDpi = HRESULT(WINAPI*)(int);
        auto fn = reinterpret_cast<FnSetDpi>(
            reinterpret_cast<void*>(GetProcAddress(shcore, "SetProcessDpiAwareness")));
        if (fn) fn(2);
    } else {
        SetProcessDPIAware();
    }
}

void terminate_running_opendm_processes(const std::wstring& target_dir) {
    HWND main_wnd = FindWindowW(L"OpenDM_MainWindow", nullptr);
    if (main_wnd) {
        SendMessageTimeoutW(main_wnd, WM_CLOSE, 0, 0, SMTO_ABORTIFHUNG, 1500, nullptr);
        Sleep(250);
    }

    using FnQueryFullImage = BOOL(WINAPI*)(HANDLE, DWORD, LPWSTR, PDWORD);
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    auto fn_query = k32 ? reinterpret_cast<FnQueryFullImage>(
        reinterpret_cast<void*>(GetProcAddress(k32, "QueryFullProcessImageNameW"))) : nullptr;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;

    DWORD self_pid = GetCurrentProcessId();
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == 0 || pe.th32ProcessID == self_pid) continue;
            bool name_match = (_wcsicmp(pe.szExeFile, L"OpenDM.exe") == 0 ||
                               _wcsicmp(pe.szExeFile, L"OpenDMHost.exe") == 0);
            if (!name_match) continue;

            HANDLE hp = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (!hp) hp = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_INFORMATION, FALSE, pe.th32ProcessID);
            if (!hp) continue;

            bool should_kill = true;
            if (fn_query && !target_dir.empty()) {
                wchar_t proc_path[MAX_PATH * 2]{};
                DWORD len = MAX_PATH * 2;
                if (fn_query(hp, 0, proc_path, &len)) {
                    should_kill = starts_with_icase_w(std::wstring(proc_path, len), target_dir);
                }
            }
            if (should_kill) {
                TerminateProcess(hp, 0);
                WaitForSingleObject(hp, 1500);
            }
            CloseHandle(hp);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

bool create_shortcut_w(const std::wstring& lnk_path, const std::wstring& target_path,
                       const std::wstring& args, const std::wstring& work_dir,
                       const std::wstring& desc) {
    IShellLinkW* psl = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IShellLinkW, reinterpret_cast<void**>(&psl));
    if (FAILED(hr) || !psl) return false;

    psl->SetPath(target_path.c_str());
    if (!args.empty()) psl->SetArguments(args.c_str());
    if (!work_dir.empty()) psl->SetWorkingDirectory(work_dir.c_str());
    if (!desc.empty()) psl->SetDescription(desc.c_str());

    IPersistFile* ppf = nullptr;
    hr = psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf));
    bool ok = false;
    if (SUCCEEDED(hr) && ppf) {
        ok = SUCCEEDED(ppf->Save(lnk_path.c_str(), TRUE));
        ppf->Release();
    }
    psl->Release();
    return ok;
}

bool is_safe_rel_path(const std::wstring& rel) {
    if (rel.empty()) return false;
    if (rel[0] == L'\\' || rel[0] == L'/') return false;
    if (rel.find(L':') != std::wstring::npos) return false;
    if (rel.find(L"..") != std::wstring::npos) return false;
    return true;
}

bool write_binary_file_w(const std::wstring& path, const uint8_t* data, size_t len) {
    std::wstring dir = get_parent_dir_w(path);
    if (!dir.empty() && !ensure_directory_exists_w(dir)) return false;

    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    size_t written_total = 0;
    while (written_total < len) {
        DWORD chunk = 0;
        DWORD to_write = static_cast<DWORD>(std::min<size_t>(len - written_total, 1024U * 1024U));
        if (!WriteFile(h, data + written_total, to_write, &chunk, nullptr) || chunk == 0) {
            CloseHandle(h);
            return false;
        }
        written_total += chunk;
    }
    CloseHandle(h);
    return true;
}

uint32_t read_le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool extract_payload_to_dir(const std::wstring& target_dir, uint64_t& total_bytes_out,
                            std::string& err_out, HWND progress_hwnd = nullptr) {
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_INSTALLER_PAYLOAD), RT_RCDATA);
    if (!res) {
        err_out = "Embedded installer payload resource not found.";
        return false;
    }
    DWORD res_size = SizeofResource(nullptr, res);
    HGLOBAL loaded = LoadResource(nullptr, res);
    const auto* buf = loaded ? static_cast<const uint8_t*>(LockResource(loaded)) : nullptr;
    if (!buf || res_size < 12 || std::memcmp(buf, "ODMPKG01", 8) != 0) {
        err_out = "Corrupted installer payload header.";
        return false;
    }

    uint32_t count = read_le32(buf + 8);
    size_t off = 12;
    total_bytes_out = 0;

    for (uint32_t i = 0; i < count; ++i) {
        if (off + 4 > res_size) { err_out = "Truncated payload entry path length."; return false; }
        uint32_t path_len = read_le32(buf + off);
        off += 4;
        if (path_len == 0 || off + path_len + 4 > res_size) { err_out = "Truncated payload entry path."; return false; }
        std::string rel_utf8(reinterpret_cast<const char*>(buf + off), path_len);
        off += path_len;

        uint32_t data_len = read_le32(buf + off);
        off += 4;
        if (off + data_len > res_size) { err_out = "Truncated payload file data."; return false; }

        std::wstring rel_w = utf8_to_wide(rel_utf8);
        if (!is_safe_rel_path(rel_w)) {
            err_out = "Unsafe path detected in payload: " + rel_utf8;
            return false;
        }

        std::wstring dest_path = join_path_w(target_dir, rel_w);
        if (!write_binary_file_w(dest_path, buf + off, data_len)) {
            err_out = "Failed to write file: " + wide_to_utf8(dest_path);
            return false;
        }
        off += data_len;
        total_bytes_out += data_len;

        if (progress_hwnd && count > 0) {
            int pct = 20 + static_cast<int>((static_cast<uint64_t>(i + 1) * 55ULL) / count);
            PostMessageW(progress_hwnd, WM_INSTALL_PROGRESS, static_cast<WPARAM>(pct), 0);
        }
    }
    return true;
}

bool write_uninstall_registry(const std::wstring& install_dir, const std::wstring& uninst_exe, uint64_t size_bytes) {
    const wchar_t* subkey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OpenDM";
    HKEY hk = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, subkey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hk, nullptr) != ERROR_SUCCESS) {
        return false;
    }

    auto set_sz = [&](const wchar_t* name, const std::wstring& val) {
        RegSetValueExW(hk, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()),
                       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    };
    auto set_dw = [&](const wchar_t* name, DWORD val) {
        RegSetValueExW(hk, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(val));
    };

    std::wstring app_exe = join_path_w(install_dir, L"OpenDM.exe");
    set_sz(L"DisplayName", L"OpenDM Download Manager");
    set_sz(L"DisplayVersion", OPENDM_VERSION_STR_W);
    set_sz(L"Publisher", L"OpenDM");
    set_sz(L"DisplayIcon", app_exe + L",0");
    set_sz(L"InstallLocation", install_dir);
    set_sz(L"UninstallString", L"\"" + uninst_exe + L"\" --uninstall");
    set_sz(L"QuietUninstallString", L"\"" + uninst_exe + L"\" --uninstall --silent");
    set_dw(L"EstimatedSize", static_cast<DWORD>(std::max<uint64_t>(1, size_bytes / 1024ULL)));
    set_dw(L"NoModify", 1);
    set_dw(L"NoRepair", 1);

    RegCloseKey(hk);
    return true;
}

void apply_run_at_startup(const std::wstring& app_exe, bool enable) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE, &hk) != ERROR_SUCCESS) {
        return;
    }
    if (enable) {
        std::wstring val = L"\"" + app_exe + L"\" --minimized";
        RegSetValueExW(hk, L"OpenDM", 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()),
                       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hk, L"OpenDM");
    }
    RegCloseKey(hk);
}

std::wstring query_reg_sz_hkcu(const wchar_t* subkey, const wchar_t* value_name) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, subkey, 0, KEY_READ, &hk) != ERROR_SUCCESS || !hk) {
        return L"";
    }
    wchar_t buf[MAX_PATH * 2]{};
    DWORD bytes = sizeof(buf);
    DWORD type = 0;
    std::wstring res;
    if (RegQueryValueExW(hk, value_name, nullptr, &type, reinterpret_cast<BYTE*>(buf), &bytes) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ) && bytes >= sizeof(wchar_t)) {
        size_t chars = bytes / sizeof(wchar_t);
        while (chars > 0 && buf[chars - 1] == L'\0') --chars;
        res.assign(buf, chars);
    }
    RegCloseKey(hk);
    return res;
}

bool is_run_at_startup_enabled() {
    return !query_reg_sz_hkcu(L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"OpenDM").empty();
}

ExistingInstallInfo detect_existing_install() {
    ExistingInstallInfo info;
    const wchar_t* uninst_key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OpenDM";
    std::wstring loc = query_reg_sz_hkcu(uninst_key, L"InstallLocation");
    if (!loc.empty() &&
        GetFileAttributesW(join_path_w(loc, L"OpenDM.exe").c_str()) != INVALID_FILE_ATTRIBUTES) {
        info.found = true;
        info.dir = loc;
        info.version = wide_to_utf8(query_reg_sz_hkcu(uninst_key, L"DisplayVersion"));
        if (info.version.empty()) info.version = "1.0.0";
    }
    return info;
}

bool perform_install(const InstallConfig& cfg, std::string& err_out, HWND progress_hwnd = nullptr) {
    if (cfg.install_dir.empty()) {
        err_out = "Install directory cannot be empty.";
        return false;
    }

    wchar_t full_dir[MAX_PATH * 2]{};
    DWORD dn = GetFullPathNameW(cfg.install_dir.c_str(), MAX_PATH * 2, full_dir, nullptr);
    std::wstring install_dir = (dn > 0 && dn < MAX_PATH * 2) ? std::wstring(full_dir, dn) : cfg.install_dir;
    while (install_dir.size() > 3 && (install_dir.back() == L'\\' || install_dir.back() == L'/')) {
        install_dir.pop_back();
    }

    if (progress_hwnd) PostMessageW(progress_hwnd, WM_INSTALL_PROGRESS, 10, 0);
    ExistingInstallInfo prev = detect_existing_install();
    if (prev.found && !iequals_w(prev.dir, install_dir.c_str())) {
        terminate_running_opendm_processes(prev.dir);
    }
    terminate_running_opendm_processes(install_dir);

    if (!ensure_directory_exists_w(install_dir)) {
        err_out = "Could not create install directory: " + wide_to_utf8(install_dir);
        return false;
    }

    // Installed mode stores app state in %APPDATA%\OpenDM, not portable.flag next to exe
    DeleteFileW(join_path_w(install_dir, L"portable.flag").c_str());

    uint64_t total_bytes = 0;
    if (!extract_payload_to_dir(install_dir, total_bytes, err_out, progress_hwnd)) {
        return false;
    }

    if (progress_hwnd) PostMessageW(progress_hwnd, WM_INSTALL_PROGRESS, 80, 0);
    std::wstring uninst_exe = join_path_w(install_dir, L"Uninstall.exe");
    std::wstring self_exe = get_self_exe_path_w();
    if (!iequals_w(self_exe, uninst_exe.c_str())) {
        CopyFileW(self_exe.c_str(), uninst_exe.c_str(), FALSE);
    }

    std::wstring app_exe = join_path_w(install_dir, L"OpenDM.exe");
    std::wstring host_exe = join_path_w(install_dir, L"OpenDMHost.exe");
    std::wstring ext_dir = join_path_w(install_dir, L"extension");

    if (cfg.create_desktop_shortcut) {
        std::wstring desk = get_desktop_dir_w();
        if (!desk.empty()) {
            create_shortcut_w(join_path_w(desk, L"OpenDM.lnk"), app_exe, L"", install_dir, L"OpenDM Download Manager");
        }
    }

    if (cfg.create_start_menu) {
        std::wstring progs = get_start_menu_programs_dir_w();
        if (!progs.empty()) {
            std::wstring sm_dir = join_path_w(progs, L"OpenDM");
            ensure_directory_exists_w(sm_dir);
            create_shortcut_w(join_path_w(sm_dir, L"OpenDM.lnk"), app_exe, L"", install_dir, L"OpenDM Download Manager");
            create_shortcut_w(join_path_w(sm_dir, L"OpenDM Browser Extension.lnk"), ext_dir, L"", ext_dir, L"OpenDM Browser Extension Folder");
            create_shortcut_w(join_path_w(sm_dir, L"Uninstall OpenDM.lnk"), uninst_exe, L"--uninstall", install_dir, L"Uninstall OpenDM");
        }
    }

    if (progress_hwnd) PostMessageW(progress_hwnd, WM_INSTALL_PROGRESS, 90, 0);
    if (cfg.register_browser_host) {
        std::string bh_err;
        if (!register_browser_native_hosts(host_exe, &bh_err, cfg.chrome_store_id, cfg.edge_store_id)) {
            err_out = bh_err;
            return false;
        }
    }

    apply_run_at_startup(app_exe, cfg.launch_at_startup);
    write_uninstall_registry(install_dir, uninst_exe, total_bytes);

    if (progress_hwnd) PostMessageW(progress_hwnd, WM_INSTALL_PROGRESS, 100, 0);
    return true;
}

void remove_tree_best_effort(const std::wstring& dir, const std::wstring& skip_file) {
    WIN32_FIND_DATAW fd{};
    HANDLE hf = FindFirstFileW(join_path_w(dir, L"*").c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring full = join_path_w(dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                remove_tree_best_effort(full, skip_file);
                RemoveDirectoryW(full.c_str());
            } else {
                if (!skip_file.empty() && iequals_w(full, skip_file.c_str())) continue;
                SetFileAttributesW(full.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(full.c_str());
            }
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    RemoveDirectoryW(dir.c_str());
}

std::wstring query_install_location_from_reg() {
    return query_reg_sz_hkcu(L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OpenDM", L"InstallLocation");
}

int perform_uninstall(bool silent, bool remove_data, bool* did_uninstall = nullptr) {
    if (did_uninstall) *did_uninstall = false;
    std::wstring self_exe = get_self_exe_path_w();
    std::wstring self_dir = get_parent_dir_w(self_exe);
    std::wstring install_dir;

    if (iequals_w(get_basename_w(self_exe), L"Uninstall.exe") &&
        GetFileAttributesW(join_path_w(self_dir, L"OpenDM.exe").c_str()) != INVALID_FILE_ATTRIBUTES) {
        install_dir = self_dir;
    } else {
        install_dir = query_install_location_from_reg();
        if (install_dir.empty()) {
            std::wstring def_dir = get_default_install_dir_w();
            if (GetFileAttributesW(join_path_w(def_dir, L"OpenDM.exe").c_str()) != INVALID_FILE_ATTRIBUTES) {
                install_dir = def_dir;
            }
        }
    }

    if (!silent) {
        std::string prompt = tr(
            "Uninstall OpenDM Download Manager from this computer?",
            "Bạn có muốn gỡ cài đặt OpenDM khỏi máy tính không?");
        if (MessageBoxW(nullptr, utf8_to_wide(prompt).c_str(), L"OpenDM Uninstall",
                        MB_YESNO | MB_ICONQUESTION) != IDYES) {
            return 0;
        }
    }

    terminate_running_opendm_processes(install_dir);

    std::wstring desk = get_desktop_dir_w();
    if (!desk.empty()) {
        DeleteFileW(join_path_w(desk, L"OpenDM.lnk").c_str());
    }
    std::wstring progs = get_start_menu_programs_dir_w();
    if (!progs.empty()) {
        std::wstring sm_dir = join_path_w(progs, L"OpenDM");
        remove_tree_best_effort(sm_dir, L"");
    }

    apply_run_at_startup(L"", false);
    unregister_browser_native_hosts();
    RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OpenDM");

    if (remove_data) {
        wchar_t appdata[MAX_PATH * 2]{};
        if (GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH * 2) > 0) {
            remove_tree_best_effort(join_path_w(appdata, L"OpenDM"), L"");
        }
    }

    if (did_uninstall) *did_uninstall = true;
    if (!silent) {
        MessageBoxW(nullptr,
                    utf8_to_wide(tr("OpenDM has been uninstalled.", "Đã gỡ cài đặt OpenDM.")).c_str(),
                    L"OpenDM Uninstall", MB_OK | MB_ICONINFORMATION);
    }

    if (!install_dir.empty() && GetFileAttributesW(install_dir.c_str()) != INVALID_FILE_ATTRIBUTES) {
        remove_tree_best_effort(install_dir, self_exe);
        if (iequals_w(get_basename_w(self_exe), L"Uninstall.exe") && starts_with_icase_w(self_exe, install_dir)) {
            std::wstring cmdline = L"cmd.exe /c ping 127.0.0.1 -n 3 >nul & del /f /q \"" + self_exe +
                                   L"\" & rmdir /s /q \"" + install_dir + L"\"";
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (CreateProcessW(nullptr, cmdline.data(),
                               nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
        }
    }

    return 0;
}

void refresh_installer_texts(InstallerState* st) {
    if (!st || !st->hwnd) return;
    set_window_text_utf8(st->hwnd, tr("OpenDM Setup", "Trình cài đặt OpenDM"));
    set_window_text_utf8(st->btn_lang, current_language() == Lang::Vi ? "English" : "Tiếng Việt");

    set_window_text_utf8(st->lbl_dir, tr("Destination folder:", "Thư mục cài đặt:"));
    set_window_text_utf8(st->btn_browse, tr("Browse...", "Chọn..."));
    set_window_text_utf8(st->chk_desktop, tr("Create Desktop shortcut", "Tạo biểu tượng trên màn hình (Desktop)"));
    set_window_text_utf8(st->chk_startmenu, tr("Create Start Menu shortcuts", "Tạo lối tắt trong Start Menu"));
    set_window_text_utf8(st->chk_browser, tr("Auto-register Browser Native Host (Chrome, Edge, Brave, CocCoc, Firefox)",
                                             "Tự động đăng ký Native Host trình duyệt (Chrome, Edge, Cốc Cốc, Firefox)"));
    set_window_text_utf8(st->chk_startup, tr("Launch OpenDM when Windows starts", "Khởi chạy OpenDM cùng Windows"));
    set_window_text_utf8(st->chk_launch, tr("Launch OpenDM after setup finishes", "Mở OpenDM ngay sau khi cài đặt xong"));
    if (st->existing_found) {
        std::string ver = st->existing_version.empty() ? "1.0.0" : st->existing_version;
        std::string note = std::string(tr(
            "Detected existing OpenDM v",
            "Đã phát hiện OpenDM v")) + ver + tr(
            " installed on this PC. Updating preserves your settings and download list.",
            " đã cài trên máy. Cập nhật sẽ giữ nguyên cấu hình & danh sách tải.");
        set_window_text_utf8(st->lbl_note, note);
        set_window_text_utf8(st->btn_uninstall, tr("Uninstall...", "Gỡ cài đặt..."));
        set_window_text_utf8(st->btn_install, tr("Update", "Cập nhật"));
    } else {
        set_window_text_utf8(st->lbl_note, tr(
            "No administrator privileges required. Fixed Extension ID is pre-configured automatically.",
            "Không cần quyền Admin. ID tiện ích trình duyệt được cố định và cấu hình sẵn."));
        set_window_text_utf8(st->btn_install, tr("Install", "Cài đặt"));
    }
    set_window_text_utf8(st->btn_cancel, tr("Cancel", "Hủy"));

    set_window_text_utf8(st->lbl_progress, tr("Installing OpenDM files...", "Đang cài đặt các tệp OpenDM..."));

    set_window_text_utf8(st->lbl_done_title, tr(
        "OpenDM has been installed successfully!",
        "Cài đặt OpenDM thành công!"));
    bool has_store_id = (!st->cfg.chrome_store_id.empty() || !st->cfg.edge_store_id.empty());
    if (has_store_id) {
        set_window_text_utf8(st->grp_ext, tr(
            "Browser Extension — 1-Click Auto Prompt Enabled",
            "Tiện ích Trình duyệt — Tự động nhắc bật (1-Click)"));
        set_window_text_utf8(st->lbl_ext_guide, tr(
            "Store integration is registered! Simply click a browser below and accept \"Enable OpenDM Integration\".\n"
            "(Or drag the highlighted extension folder onto the browser's extensions page.)",
            "Đã đăng ký tự động từ Store! Chỉ cần bấm mở trình duyệt bên dưới và chọn \"Bật tiện ích OpenDM\".\n"
            "(Hoặc kéo-thả thư mục extension được bôi xanh vào trang tiện ích trình duyệt.)"));
    } else {
        set_window_text_utf8(st->grp_ext, tr(
            "Browser Extension — Easy 2-Step Drag && Drop",
            "Cài Tiện ích Trình duyệt — 2 Bước Kéo && Thả"));
        set_window_text_utf8(st->lbl_ext_guide, tr(
            "1. Click your browser below (it opens the Extensions page + highlights the extension folder).\n"
            "2. Turn ON \"Developer mode\" (top corner), then drag & drop the highlighted \"extension\" folder in!",
            "1. Bấm nút trình duyệt bên dưới (tự mở trang Tiện ích + bôi xanh sẵn thư mục extension).\n"
            "2. Bật \"Chế độ dành cho nhà phát triển\" (Developer mode), rồi kéo-thả thư mục \"extension\" vào!"));
    }
    for (size_t i = 0; i < 3; ++i) {
        if (i < st->browsers.size()) {
            std::string lbl = std::string(tr("Open ", "Mở ")) + st->browsers[i].name;
            set_window_text_utf8(st->btn_browser[i], lbl);
        }
    }
    set_window_text_utf8(st->btn_open_ext, tr("Open Folder", "Mở thư mục"));
    set_window_text_utf8(st->btn_copy_ext, tr("Copy Path", "Sao chép đường dẫn"));
    set_window_text_utf8(st->btn_finish, tr("Finish", "Hoàn tất"));

    InvalidateRect(st->hwnd, nullptr, TRUE);
}

void switch_page(InstallerState* st, int p) {
    st->page = p;
    auto v = [&](int target) { return st->page == target ? SW_SHOW : SW_HIDE; };

    for (HWND h : {st->lbl_dir, st->ed_dir, st->btn_browse, st->chk_desktop, st->chk_startmenu,
                   st->chk_browser, st->chk_startup, st->chk_launch, st->lbl_note,
                   st->btn_install, st->btn_cancel}) {
        ShowWindow(h, v(0));
    }
    if (st->btn_uninstall) {
        ShowWindow(st->btn_uninstall, (st->page == 0 && st->existing_found) ? SW_SHOW : SW_HIDE);
    }
    for (HWND h : {st->lbl_progress, st->prog_bar}) {
        ShowWindow(h, v(1));
    }
    for (HWND h : {st->lbl_done_title, st->grp_ext, st->lbl_ext_guide, st->ed_ext_path,
                   st->btn_open_ext, st->btn_copy_ext, st->lbl_copy_status, st->btn_finish}) {
        ShowWindow(h, v(2));
    }
    for (size_t i = 0; i < 3; ++i) {
        bool show_b = (st->page == 2) && (i < st->browsers.size());
        ShowWindow(st->btn_browser[i], show_b ? SW_SHOW : SW_HIDE);
    }
    InvalidateRect(st->hwnd, nullptr, TRUE);
}

DWORD WINAPI install_worker_thread(LPVOID param) {
    auto* st = static_cast<InstallerState*>(param);
    std::string err;
    bool ok = perform_install(st->cfg, err, st->hwnd);
    st->install_succeeded = ok;
    st->install_error = err;
    PostMessageW(st->hwnd, WM_INSTALL_DONE, ok ? 1 : 0, 0);
    return 0;
}

void paint_header_banner(HWND hwnd, HDC hdc, InstallerState* st) {
    RECT cr{};
    GetClientRect(hwnd, &cr);
    const auto& th = active_theme();
    int banner_h = scale_dpi(hwnd, 76);

    COLORREF top = th.dark ? RGB(14, 52, 40) : RGB(15, 118, 86);
    COLORREF bot = th.dark ? RGB(10, 36, 28) : RGB(10, 92, 67);
    for (int y = 0; y < banner_h; ++y) {
        int r = GetRValue(top) + (GetRValue(bot) - GetRValue(top)) * y / std::max(1, banner_h);
        int g = GetGValue(top) + (GetGValue(bot) - GetGValue(top)) * y / std::max(1, banner_h);
        int b = GetBValue(top) + (GetBValue(bot) - GetBValue(top)) * y / std::max(1, banner_h);
        SetBkColor(hdc, RGB(r, g, b));
        RECT row{0, y, cr.right, y + 1};
        ExtTextOutW(hdc, 0, 0, ETO_OPAQUE, &row, nullptr, 0, nullptr);
    }

    // Bottom highlight hairline
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(52, 211, 153));
    HGDIOBJ op = SelectObject(hdc, pen);
    MoveToEx(hdc, 0, banner_h - 1, nullptr);
    LineTo(hdc, cr.right, banner_h - 1);
    SelectObject(hdc, op);
    DeleteObject(pen);

    int sc16 = scale_dpi(hwnd, 18);
    int icon_sz = scale_dpi(hwnd, 40);
    if (st && st->app_icon) {
        DrawIconEx(hdc, sc16, (banner_h - icon_sz) / 2, st->app_icon, icon_sz, icon_sz, 0, nullptr, DI_NORMAL);
    }

    int tx = sc16 + icon_sz + scale_dpi(hwnd, 14);
    HGDIOBJ of = SelectObject(hdc, get_ui_bold_font(hwnd));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(248, 253, 250));
    RECT rt_title{tx, scale_dpi(hwnd, 16), cr.right - scale_dpi(hwnd, 120), scale_dpi(hwnd, 42)};
    std::wstring title = utf8_to_wide(tr("OpenDM Download Manager Setup", "Cài đặt OpenDM Download Manager"));
    DrawTextW(hdc, title.c_str(), -1, &rt_title, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    SelectObject(hdc, get_ui_font(hwnd));
    SetTextColor(hdc, RGB(196, 240, 221));
    RECT rt_sub{tx, scale_dpi(hwnd, 40), cr.right - scale_dpi(hwnd, 120), scale_dpi(hwnd, 64)};
    std::wstring sub = utf8_to_wide(std::string("v") + OPENDM_VERSION_STR + "  •  " + kArchLabel + "  •  " +
                                    tr("Native Win32 Clean-Room", "Bản cài đặt chuẩn Windows"));
    DrawTextW(hdc, sub.c_str(), -1, &rt_sub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(hdc, of);
}

void copy_text_to_clipboard(HWND hwnd, const std::wstring& text) {
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hg) {
        void* p = GlobalLock(hg);
        if (p) {
            std::memcpy(p, text.c_str(), bytes);
            GlobalUnlock(hg);
            SetClipboardData(CF_UNICODETEXT, hg);
        } else {
            GlobalFree(hg);
        }
    }
    CloseClipboard();
}

LRESULT CALLBACK installer_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<InstallerState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<InstallerState*>(cs->lpCreateParams);
            st->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

            st->app_icon = static_cast<HICON>(LoadImageW(
                GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_OPENDM_APP),
                IMAGE_ICON, scale_dpi(hwnd, 40), scale_dpi(hwnd, 40), LR_DEFAULTCOLOR));

            auto sc = [&](int v) { return scale_dpi(hwnd, v); };

            st->btn_lang = create_button(hwnd, "English", sc(474), sc(24), sc(90), sc(26), 901);

            // Page 0: Install options
            st->lbl_dir = create_label(hwnd, "", sc(22), sc(96), sc(300), sc(18), 909);
            st->ed_dir = create_edit(hwnd, wide_to_utf8(st->cfg.install_dir), sc(22), sc(118), sc(446), sc(24), 910);
            st->btn_browse = create_button(hwnd, "", sc(476), sc(117), sc(86), sc(26), 911);

            st->chk_desktop = create_checkbox(hwnd, "", sc(22), sc(158), sc(530), sc(22), 912, st->cfg.create_desktop_shortcut);
            st->chk_startmenu = create_checkbox(hwnd, "", sc(22), sc(184), sc(530), sc(22), 913, st->cfg.create_start_menu);
            st->chk_browser = create_checkbox(hwnd, "", sc(22), sc(210), sc(540), sc(22), 914, st->cfg.register_browser_host);
            st->chk_startup = create_checkbox(hwnd, "", sc(22), sc(236), sc(530), sc(22), 915, st->cfg.launch_at_startup);
            st->chk_launch = create_checkbox(hwnd, "", sc(22), sc(262), sc(530), sc(22), 916, st->cfg.launch_after_install);
            st->lbl_note = create_label(hwnd, "", sc(22), sc(300), sc(540), sc(36), 917);

            st->btn_uninstall = create_button(hwnd, "", sc(22), sc(378), sc(116), sc(28), 922, false);
            st->btn_install = create_button(hwnd, "", sc(364), sc(378), sc(104), sc(28), 920, true);
            st->btn_cancel = create_button(hwnd, "", sc(474), sc(378), sc(88), sc(28), 921, false);

            // Page 1: Installing progress
            st->lbl_progress = create_label(hwnd, "", sc(22), sc(160), sc(540), sc(22), 930);
            st->prog_bar = CreateWindowExW(0, PROGRESS_CLASSW, nullptr, WS_CHILD | PBS_SMOOTH,
                                           sc(22), sc(192), sc(540), sc(22), hwnd,
                                           reinterpret_cast<HMENU>(931), GetModuleHandleW(nullptr), nullptr);
            SendMessageW(st->prog_bar, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

            // Page 2: Finish + Extension Guide
            st->browsers = detect_installed_chromium_browsers();
            if (st->browsers.size() > 3) st->browsers.resize(3);

            st->lbl_done_title = create_label(hwnd, "", sc(22), sc(88), sc(540), sc(22), 940);
            SendMessageW(st->lbl_done_title, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_bold_font(hwnd)), TRUE);

            st->grp_ext = create_groupbox(hwnd, "", sc(22), sc(116), sc(540), sc(246), 941);
            st->lbl_ext_guide = create_label(hwnd, "", sc(36), sc(138), sc(512), sc(68), 942);
            for (int i = 0; i < 3; ++i) {
                st->btn_browser[i] = create_button(hwnd, "", sc(36 + i * 174), sc(212), sc(164), sc(28), 960 + i, false);
            }
            st->ed_ext_path = create_edit(hwnd, "", sc(36), sc(252), sc(512), sc(24), 943, ES_READONLY);
            st->btn_open_ext = create_button(hwnd, "", sc(36), sc(286), sc(156), sc(28), 944, false);
            st->btn_copy_ext = create_button(hwnd, "", sc(200), sc(286), sc(156), sc(28), 945, false);
            st->lbl_copy_status = create_label(hwnd, "", sc(364), sc(291), sc(184), sc(20), 946);

            st->btn_finish = create_button(hwnd, "", sc(464), sc(378), sc(98), sc(28), 950, true);

            apply_window_theme(hwnd, true);
            apply_dialog_controls_theme(hwnd);
            refresh_installer_texts(st);
            if (st->page == 2) {
                std::wstring preview_ext = join_path_w(st->cfg.install_dir, L"extension");
                set_window_text_utf8(st->ed_ext_path, wide_to_utf8(preview_ext));
            }
            switch_page(st, st->page);
            return 0;
        }
        case WM_ERASEBKGND: {
            if (handle_themed_erase_bkgnd(hwnd, reinterpret_cast<HDC>(wp), false)) {
                return 1;
            }
            break;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            paint_header_banner(hwnd, hdc, st);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            COLORREF ov = CLR_INVALID;
            if (st && (reinterpret_cast<HWND>(lp) == st->lbl_done_title ||
                       (st->existing_found && reinterpret_cast<HWND>(lp) == st->lbl_note))) {
                ov = active_theme().status_complete;
            }
            return handle_themed_ctlcolor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp), nullptr, ov);
        }
        case WM_INSTALL_PROGRESS: {
            if (st && st->prog_bar) {
                SendMessageW(st->prog_bar, PBM_SETPOS, wp, 0);
            }
            return 0;
        }
        case WM_INSTALL_DONE: {
            if (!st) return 0;
            if (wp != 0) {
                std::wstring ext_dir = join_path_w(st->cfg.install_dir, L"extension");
                set_window_text_utf8(st->ed_ext_path, wide_to_utf8(ext_dir));
                set_window_text_utf8(st->lbl_copy_status, "");
                switch_page(st, 2);
            } else {
                std::string msg_err = std::string(tr("Installation failed:\n", "Cài đặt thất bại:\n")) + st->install_error;
                MessageBoxW(hwnd, utf8_to_wide(msg_err).c_str(), L"OpenDM Setup", MB_OK | MB_ICONERROR);
                switch_page(st, 0);
            }
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            switch (LOWORD(wp)) {
                case 901:
                    set_language(current_language() == Lang::Vi ? Lang::En : Lang::Vi);
                    refresh_installer_texts(st);
                    return 0;
                case 911: {
                    std::string picked = browse_for_folder_utf8(
                        hwnd,
                        tr("Select OpenDM installation folder", "Chọn thư mục cài đặt OpenDM"),
                        get_window_text_utf8(st->ed_dir));
                    if (!picked.empty()) {
                        std::wstring wp_dir = utf8_to_wide(picked);
                        std::wstring base = get_basename_w(wp_dir);
                        if (!iequals_w(base, L"OpenDM")) {
                            wp_dir = join_path_w(wp_dir, L"OpenDM");
                        }
                        set_window_text_utf8(st->ed_dir, wide_to_utf8(wp_dir));
                    }
                    return 0;
                }
                case 920: {
                    st->cfg.install_dir = utf8_to_wide(trim_ascii(get_window_text_utf8(st->ed_dir)));
                    st->cfg.create_desktop_shortcut = (SendMessageW(st->chk_desktop, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    st->cfg.create_start_menu = (SendMessageW(st->chk_startmenu, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    st->cfg.register_browser_host = (SendMessageW(st->chk_browser, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    st->cfg.launch_at_startup = (SendMessageW(st->chk_startup, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    st->cfg.launch_after_install = (SendMessageW(st->chk_launch, BM_GETCHECK, 0, 0) == BST_CHECKED);

                    SendMessageW(st->prog_bar, PBM_SETPOS, 5, 0);
                    switch_page(st, 1);
                    HANDLE th = CreateThread(nullptr, 0, install_worker_thread, st, 0, nullptr);
                    if (th) CloseHandle(th);
                    return 0;
                }
                case 921:
                    st->close_app = true;
                    DestroyWindow(hwnd);
                    return 0;
                case 922: {
                    bool did_uninst = false;
                    perform_uninstall(false, false, &did_uninst);
                    if (did_uninst) {
                        st->close_app = true;
                        DestroyWindow(hwnd);
                    }
                    return 0;
                }
                case 944: {
                    std::wstring ext_dir = join_path_w(st->cfg.install_dir, L"extension");
                    open_folder_selected_in_explorer(ext_dir);
                    return 0;
                }
                case 945: {
                    std::wstring ext_dir = join_path_w(st->cfg.install_dir, L"extension");
                    copy_text_to_clipboard(hwnd, ext_dir);
                    set_window_text_utf8(st->lbl_copy_status, tr("Copied!", "Đã sao chép!"));
                    return 0;
                }
                case 960:
                case 961:
                case 962: {
                    size_t bidx = static_cast<size_t>(LOWORD(wp) - 960);
                    if (bidx < st->browsers.size()) {
                        std::wstring ext_dir = join_path_w(st->cfg.install_dir, L"extension");
                        copy_text_to_clipboard(hwnd, ext_dir);
                        launch_browser_extensions_helper(st->browsers[bidx], ext_dir);
                        set_window_text_utf8(st->lbl_copy_status, tr("Browser & folder opened!", "Đã mở trình duyệt & thư mục!"));
                    }
                    return 0;
                }
                case 950:
                    if (st->install_succeeded && st->cfg.launch_after_install) {
                        std::wstring app_exe = join_path_w(st->cfg.install_dir, L"OpenDM.exe");
                        ShellExecuteW(nullptr, L"open", app_exe.c_str(), nullptr, st->cfg.install_dir.c_str(), SW_SHOWNORMAL);
                    }
                    st->close_app = true;
                    DestroyWindow(hwnd);
                    return 0;
            }
            break;
        }
        case WM_CLOSE:
            if (st && st->page == 1) return 0; // Block close while copying files
            if (st) st->close_app = true;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (st && st->app_icon) {
                DestroyIcon(st->app_icon);
                st->app_icon = nullptr;
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

} // namespace opendm::installer

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    using namespace opendm;
    using namespace opendm::installer;

    enable_per_monitor_dpi();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES | ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&icc);
    detect_initial_language();

    InstallConfig cfg;
    cfg.install_dir = get_default_install_dir_w();

    bool silent = false;
    bool uninstall_mode = false;
    bool remove_data = false;
    bool preview_finish = false;
    bool preview_update = false;
    bool dir_overridden = false;
    bool startup_overridden = false;

    std::wstring self_name = get_basename_w(get_self_exe_path_w());
    if (iequals_w(self_name, L"Uninstall.exe")) {
        uninstall_mode = true;
    }

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            std::wstring arg = argv[i];
            if (iequals_w(arg, L"--silent") || iequals_w(arg, L"/S")) silent = true;
            else if (iequals_w(arg, L"--uninstall") || iequals_w(arg, L"/U")) uninstall_mode = true;
            else if (iequals_w(arg, L"--remove-data")) remove_data = true;
            else if (iequals_w(arg, L"--no-launch")) cfg.launch_after_install = false;
            else if (iequals_w(arg, L"--no-shortcuts")) {
                cfg.create_desktop_shortcut = false;
                cfg.create_start_menu = false;
            } else if (iequals_w(arg, L"--no-browser-host")) cfg.register_browser_host = false;
            else if (iequals_w(arg, L"--startup")) { cfg.launch_at_startup = true; startup_overridden = true; }
            else if (iequals_w(arg, L"--no-startup")) { cfg.launch_at_startup = false; startup_overridden = true; }
            else if (starts_with_icase_w(arg, L"--dir=")) { cfg.install_dir = arg.substr(6); dir_overridden = true; }
            else if (starts_with_icase_w(arg, L"--chrome-store-id=")) cfg.chrome_store_id = wide_to_utf8(arg.substr(18));
            else if (starts_with_icase_w(arg, L"--edge-store-id=")) cfg.edge_store_id = wide_to_utf8(arg.substr(16));
            else if (iequals_w(arg, L"--preview-finish")) preview_finish = true;
            else if (iequals_w(arg, L"--preview-update")) preview_update = true;
            else if (iequals_w(arg, L"--lang=en")) set_language(Lang::En);
            else if (iequals_w(arg, L"--lang=vi")) set_language(Lang::Vi);
        }
        LocalFree(argv);
    }

    if (uninstall_mode) {
        int rc = perform_uninstall(silent, remove_data);
        CoUninitialize();
        return rc;
    }

    ExistingInstallInfo existing = detect_existing_install();
    if (existing.found) {
        if (!dir_overridden) cfg.install_dir = existing.dir;
        if (!startup_overridden) cfg.launch_at_startup = is_run_at_startup_enabled();
    }

    if (silent) {
        std::string err;
        bool ok = perform_install(cfg, err, nullptr);
        CoUninitialize();
        return ok ? 0 : 1;
    }

    ui::set_active_theme(ThemeMode::System, true);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = installer_wnd_proc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_OPENDM_APP));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = L"OpenDM_SetupWindow";
    RegisterClassExW(&wc);

    InstallerState st;
    st.cfg = cfg;
    st.existing_found = existing.found || preview_update;
    st.existing_version = existing.found ? existing.version : OPENDM_VERSION_STR;
    if (preview_finish) st.page = 2;
    HWND hwnd = ui::create_dialog_window(
        nullptr, L"OpenDM_SetupWindow", "OpenDM Setup",
        584, 424,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        0, &st);

    if (!hwnd) {
        CoUninitialize();
        return 1;
    }

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    CoUninitialize();
    return 0;
}
