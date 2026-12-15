#include "browser_integration.h"
#include "utf8.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

namespace opendm {

namespace {

const wchar_t* kChromiumRegPaths[] = {
    L"Software\\Google\\Chrome\\NativeMessagingHosts\\com.opendm.host",
    L"Software\\Microsoft\\Edge\\NativeMessagingHosts\\com.opendm.host",
    L"Software\\BraveSoftware\\Brave-Browser\\NativeMessagingHosts\\com.opendm.host",
    L"Software\\CocCoc\\Browser\\NativeMessagingHosts\\com.opendm.host",
    L"Software\\Chromium\\NativeMessagingHosts\\com.opendm.host",
    L"Software\\Vivaldi\\NativeMessagingHosts\\com.opendm.host",
    L"Software\\Opera Software\\Opera Stable\\NativeMessagingHosts\\com.opendm.host"
};

const wchar_t* kFirefoxRegPath = L"Software\\Mozilla\\NativeMessagingHosts\\com.opendm.host";
const wchar_t* kOpenDMStateKey = L"Software\\OpenDM";

constexpr const wchar_t* kChromeUpdateUrl = L"https://clients2.google.com/service/update2/crx";
constexpr const wchar_t* kEdgeUpdateUrl   = L"https://edge.microsoft.com/extensionwebstorebase/v1/crx";

bool is_valid_chromium_ext_id(const std::string& id) {
    if (id.size() != 32) return false;
    for (unsigned char c : id) {
        if (c < 'a' || c > 'p') return false;
    }
    return true;
}

std::string json_escape_ascii_utf8(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 16);
    for (unsigned char c : in) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\r') out += "\\r";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else out.push_back(static_cast<char>(c));
    }
    return out;
}

std::wstring get_appdata_opendm_dir_w() {
    wchar_t appdata[MAX_PATH * 2]{};
    if (GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH * 2) > 0) {
        return join_path_w(appdata, L"OpenDM");
    }
    return L"";
}

bool write_utf8_file_w(const std::wstring& path, const std::string& content) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    size_t total = 0;
    while (total < content.size()) {
        DWORD written = 0;
        if (!WriteFile(h, content.data() + total, static_cast<DWORD>(content.size() - total), &written, nullptr) || written == 0) {
            CloseHandle(h);
            return false;
        }
        total += written;
    }
    CloseHandle(h);
    return true;
}

bool set_hkcu_sz(const wchar_t* subkey, const wchar_t* value_name, const std::wstring& value) {
    HKEY hk = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_CURRENT_USER, subkey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hk, nullptr);
    if (rc != ERROR_SUCCESS || !hk) return false;
    rc = RegSetValueExW(hk, value_name, 0, REG_SZ,
                        reinterpret_cast<const BYTE*>(value.c_str()),
                        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(hk);
    return rc == ERROR_SUCCESS;
}

std::wstring query_reg_sz(HKEY root, const wchar_t* subkey, const wchar_t* value_name) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &hk) != ERROR_SUCCESS || !hk) return L"";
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

void delete_external_ext_for_id(const std::wstring& ext_id, bool is_edge) {
    if (ext_id.empty()) return;
    if (is_edge) {
        std::wstring k = L"Software\\Microsoft\\Edge\\Extensions\\" + ext_id;
        RegDeleteKeyW(HKEY_CURRENT_USER, k.c_str());
    } else {
        const wchar_t* vendors[] = {
            L"Software\\Google\\Chrome\\Extensions\\",
            L"Software\\BraveSoftware\\Brave-Browser\\Extensions\\",
            L"Software\\CocCoc\\Browser\\Extensions\\"
        };
        for (const wchar_t* prefix : vendors) {
            std::wstring k = std::wstring(prefix) + ext_id;
            RegDeleteKeyW(HKEY_CURRENT_USER, k.c_str());
        }
    }
}

bool file_exists_w(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring get_env_w(const wchar_t* name) {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH * 2);
    return (n > 0 && n < MAX_PATH * 2) ? std::wstring(buf, n) : L"";
}

std::wstring find_first_existing_exe(const std::vector<std::wstring>& candidates, const wchar_t* app_paths_subkey) {
    if (app_paths_subkey) {
        std::wstring hkcu_p = query_reg_sz(HKEY_CURRENT_USER, app_paths_subkey, nullptr);
        if (file_exists_w(hkcu_p)) return hkcu_p;
        std::wstring hklm_p = query_reg_sz(HKEY_LOCAL_MACHINE, app_paths_subkey, nullptr);
        if (file_exists_w(hklm_p)) return hklm_p;
    }
    for (const auto& p : candidates) {
        if (file_exists_w(p)) return p;
    }
    return L"";
}

} // namespace

bool register_browser_native_hosts(const std::wstring& host_exe_path,
                                   std::string* err_out,
                                   const std::string& chrome_store_id,
                                   const std::string& edge_store_id) {
    if (host_exe_path.empty() || !file_exists_w(host_exe_path)) {
        if (err_out) *err_out = "OpenDMHost.exe was not found.";
        return false;
    }

    wchar_t full_host[MAX_PATH * 2]{};
    DWORD fn = GetFullPathNameW(host_exe_path.c_str(), MAX_PATH * 2, full_host, nullptr);
    std::wstring resolved_host = (fn > 0 && fn < MAX_PATH * 2) ? std::wstring(full_host, fn) : host_exe_path;

    std::wstring manifest_dir = get_appdata_opendm_dir_w();
    if (manifest_dir.empty() || !ensure_directory_exists_w(manifest_dir)) {
        if (err_out) *err_out = "Unable to create %APPDATA%\\OpenDM directory.";
        return false;
    }

    std::vector<std::string> origins;
    origins.emplace_back(std::string("chrome-extension://") + kOpenDMExtensionId + "/");
    std::string clean_chrome_id = trim_ascii(chrome_store_id);
    std::string clean_edge_id = trim_ascii(edge_store_id);
    if (is_valid_chromium_ext_id(clean_chrome_id) && clean_chrome_id != kOpenDMExtensionId) {
        origins.emplace_back("chrome-extension://" + clean_chrome_id + "/");
    }
    if (is_valid_chromium_ext_id(clean_edge_id) &&
        clean_edge_id != kOpenDMExtensionId && clean_edge_id != clean_chrome_id) {
        origins.emplace_back("chrome-extension://" + clean_edge_id + "/");
    }

    std::string origins_block;
    for (size_t i = 0; i < origins.size(); ++i) {
        origins_block += "    \"" + origins[i] + "\"";
        if (i + 1 < origins.size()) origins_block += ",";
        origins_block += "\n";
    }

    std::wstring chromium_manifest = join_path_w(manifest_dir, L"com.opendm.host.json");
    std::wstring firefox_manifest = join_path_w(manifest_dir, L"com.opendm.host.firefox.json");

    std::string escaped_host = json_escape_ascii_utf8(wide_to_utf8(resolved_host));
    std::string chromium_json =
        "{\n"
        "  \"name\": \"com.opendm.host\",\n"
        "  \"description\": \"OpenDM Native Messaging Host\",\n"
        "  \"path\": \"" + escaped_host + "\",\n"
        "  \"type\": \"stdio\",\n"
        "  \"allowed_origins\": [\n" +
        origins_block +
        "  ]\n"
        "}\n";

    std::string firefox_json =
        "{\n"
        "  \"name\": \"com.opendm.host\",\n"
        "  \"description\": \"OpenDM Native Messaging Host\",\n"
        "  \"path\": \"" + escaped_host + "\",\n"
        "  \"type\": \"stdio\",\n"
        "  \"allowed_extensions\": [\n"
        "    \"" + std::string(kOpenDMFirefoxExtensionId) + "\"\n"
        "  ]\n"
        "}\n";

    if (!write_utf8_file_w(chromium_manifest, chromium_json) ||
        !write_utf8_file_w(firefox_manifest, firefox_json)) {
        if (err_out) *err_out = "Failed to write Native Messaging manifest JSON files.";
        return false;
    }

    bool any_ok = false;
    for (const wchar_t* subkey : kChromiumRegPaths) {
        if (set_hkcu_sz(subkey, nullptr, chromium_manifest)) {
            any_ok = true;
        }
    }
    if (set_hkcu_sz(kFirefoxRegPath, nullptr, firefox_manifest)) {
        any_ok = true;
    }

    if (is_valid_chromium_ext_id(clean_chrome_id)) {
        std::wstring cid_w = utf8_to_wide(clean_chrome_id);
        set_hkcu_sz((L"Software\\Google\\Chrome\\Extensions\\" + cid_w).c_str(), L"update_url", kChromeUpdateUrl);
        set_hkcu_sz((L"Software\\BraveSoftware\\Brave-Browser\\Extensions\\" + cid_w).c_str(), L"update_url", kChromeUpdateUrl);
        set_hkcu_sz((L"Software\\CocCoc\\Browser\\Extensions\\" + cid_w).c_str(), L"update_url", kChromeUpdateUrl);
        set_hkcu_sz(kOpenDMStateKey, L"ExternalExtChromeId", cid_w);
    }
    if (is_valid_chromium_ext_id(clean_edge_id)) {
        std::wstring eid_w = utf8_to_wide(clean_edge_id);
        set_hkcu_sz((L"Software\\Microsoft\\Edge\\Extensions\\" + eid_w).c_str(), L"update_url", kEdgeUpdateUrl);
        set_hkcu_sz(kOpenDMStateKey, L"ExternalExtEdgeId", eid_w);
    }

    if (!any_ok) {
        if (err_out) *err_out = "Failed to write HKCU NativeMessagingHosts registry keys.";
        return false;
    }
    return true;
}

void unregister_browser_native_hosts() {
    for (const wchar_t* subkey : kChromiumRegPaths) {
        RegDeleteKeyW(HKEY_CURRENT_USER, subkey);
    }
    RegDeleteKeyW(HKEY_CURRENT_USER, kFirefoxRegPath);

    std::wstring saved_chrome_id = query_reg_sz(HKEY_CURRENT_USER, kOpenDMStateKey, L"ExternalExtChromeId");
    std::wstring saved_edge_id = query_reg_sz(HKEY_CURRENT_USER, kOpenDMStateKey, L"ExternalExtEdgeId");
    delete_external_ext_for_id(saved_chrome_id, false);
    delete_external_ext_for_id(saved_edge_id, true);

    std::string const_chrome = kOpenDMChromeStoreId ? kOpenDMChromeStoreId : "";
    std::string const_edge = kOpenDMEdgeStoreId ? kOpenDMEdgeStoreId : "";
    if (!const_chrome.empty()) delete_external_ext_for_id(utf8_to_wide(const_chrome), false);
    if (!const_edge.empty()) delete_external_ext_for_id(utf8_to_wide(const_edge), true);

    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kOpenDMStateKey, 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS && hk) {
        RegDeleteValueW(hk, L"ExternalExtChromeId");
        RegDeleteValueW(hk, L"ExternalExtEdgeId");
        RegCloseKey(hk);
    }
    RegDeleteKeyW(HKEY_CURRENT_USER, kOpenDMStateKey);

    std::wstring manifest_dir = get_appdata_opendm_dir_w();
    if (!manifest_dir.empty()) {
        DeleteFileW(join_path_w(manifest_dir, L"com.opendm.host.json").c_str());
        DeleteFileW(join_path_w(manifest_dir, L"com.opendm.host.firefox.json").c_str());
    }
}

std::vector<DetectedBrowser> detect_installed_chromium_browsers() {
    std::wstring pf    = get_env_w(L"ProgramFiles");
    std::wstring pf86  = get_env_w(L"ProgramFiles(x86)");
    std::wstring local = get_env_w(L"LOCALAPPDATA");

    std::vector<DetectedBrowser> out;

    // 1. Google Chrome
    std::wstring chrome_exe = find_first_existing_exe({
        join_path_w(pf,    L"Google\\Chrome\\Application\\chrome.exe"),
        join_path_w(pf86,  L"Google\\Chrome\\Application\\chrome.exe"),
        join_path_w(local, L"Google\\Chrome\\Application\\chrome.exe")
    }, L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\chrome.exe");
    if (!chrome_exe.empty()) {
        out.push_back({"chrome", "Chrome", chrome_exe, L"chrome://extensions"});
    }

    // 2. Microsoft Edge
    std::wstring edge_exe = find_first_existing_exe({
        join_path_w(pf86,  L"Microsoft\\Edge\\Application\\msedge.exe"),
        join_path_w(pf,    L"Microsoft\\Edge\\Application\\msedge.exe"),
        join_path_w(local, L"Microsoft\\Edge\\Application\\msedge.exe")
    }, L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\msedge.exe");
    if (!edge_exe.empty()) {
        out.push_back({"edge", "Edge", edge_exe, L"edge://extensions"});
    }

    // 3. Coc Coc (popular in Vietnam)
    std::wstring coccoc_exe = find_first_existing_exe({
        join_path_w(pf,    L"CocCoc\\Browser\\Application\\browser.exe"),
        join_path_w(pf86,  L"CocCoc\\Browser\\Application\\browser.exe"),
        join_path_w(local, L"CocCoc\\Browser\\Application\\browser.exe")
    }, L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\browser.exe");
    if (!coccoc_exe.empty()) {
        out.push_back({"coccoc", "Cốc Cốc", coccoc_exe, L"coccoc://extensions"});
    }

    // 4. Brave
    std::wstring brave_exe = find_first_existing_exe({
        join_path_w(pf,    L"BraveSoftware\\Brave-Browser\\Application\\brave.exe"),
        join_path_w(pf86,  L"BraveSoftware\\Brave-Browser\\Application\\brave.exe"),
        join_path_w(local, L"BraveSoftware\\Brave-Browser\\Application\\brave.exe")
    }, L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\brave.exe");
    if (!brave_exe.empty()) {
        out.push_back({"brave", "Brave", brave_exe, L"brave://extensions"});
    }

    return out;
}

void open_folder_selected_in_explorer(const std::wstring& folder_path) {
    if (folder_path.empty()) return;
    std::wstring args = L"/select,\"" + folder_path + L"\"";
    HINSTANCE res = ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(res) <= 32) {
        ShellExecuteW(nullptr, L"open", folder_path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

bool launch_browser_extensions_helper(const DetectedBrowser& browser, const std::wstring& ext_dir) {
    bool launched = false;
    if (!browser.exe_path.empty() && file_exists_w(browser.exe_path)) {
        std::wstring cmd = L"\"" + browser.exe_path + L"\" " + browser.ext_url;
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(browser.exe_path.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                           DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            launched = true;
        } else {
            HINSTANCE res = ShellExecuteW(nullptr, L"open", browser.exe_path.c_str(),
                                          browser.ext_url.c_str(), nullptr, SW_SHOWNORMAL);
            launched = reinterpret_cast<INT_PTR>(res) > 32;
        }
    }
    if (!ext_dir.empty()) {
        open_folder_selected_in_explorer(ext_dir);
    }
    return launched;
}

std::wstring find_extension_dir_w() {
    wchar_t exe_path[MAX_PATH * 2]{};
    DWORD n = GetModuleFileNameW(nullptr, exe_path, MAX_PATH * 2);
    if (n == 0) return L"";
    std::wstring exe_dir(exe_path, n);
    size_t slash = exe_dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) exe_dir.resize(slash);

    const std::wstring candidates[] = {
        join_path_w(exe_dir, L"extension"),
        join_path_w(exe_dir, L"..\\..\\extension")
    };
    for (const auto& dir : candidates) {
        std::wstring mf = join_path_w(dir, L"manifest.json");
        if (GetFileAttributesW(mf.c_str()) != INVALID_FILE_ATTRIBUTES) {
            wchar_t resolved[MAX_PATH * 2]{};
            DWORD rn = GetFullPathNameW(dir.c_str(), MAX_PATH * 2, resolved, nullptr);
            return (rn > 0 && rn < MAX_PATH * 2) ? std::wstring(resolved, rn) : dir;
        }
    }
    return L"";
}

} // namespace opendm
