#pragma once

#include <string>
#include <vector>

namespace opendm {

// Deterministic Chromium extension ID derived from extension/manifest.json RSA-2048 SPKI "key".
inline constexpr const char* kOpenDMExtensionId = "nkblfafodcofjjpaefgpfmpilffahfaf";
inline constexpr const char* kOpenDMFirefoxExtensionId = "opendm@local";

// Optional Store IDs once published to Chrome Web Store / Microsoft Edge Add-ons.
// When non-empty (32 lowercase letters a-p), Setup registers IDM-style External Extensions
// keys so Chrome / Edge auto-prompt users to enable OpenDM with 1 click (no Developer Mode).
inline constexpr const char* kOpenDMChromeStoreId = "";
inline constexpr const char* kOpenDMEdgeStoreId = "";

struct DetectedBrowser {
    std::string id;        // "chrome", "edge", "coccoc", "brave"
    std::string name;      // Display name, e.g. "Google Chrome"
    std::wstring exe_path; // Full path to browser executable
    std::wstring ext_url;  // Extensions management URL (e.g. L"chrome://extensions")
};

// Registers Chromium-family and Firefox Native Messaging manifests in %APPDATA%\OpenDM and HKCU,
// plus optional Store External Extensions registry keys if store IDs are provided.
bool register_browser_native_hosts(const std::wstring& host_exe_path,
                                   std::string* err_out = nullptr,
                                   const std::string& chrome_store_id = kOpenDMChromeStoreId,
                                   const std::string& edge_store_id = kOpenDMEdgeStoreId);

// Unregisters all HKCU NativeMessagingHosts entries, External Extensions entries registered by
// OpenDM, and removes manifest JSONs in %APPDATA%\OpenDM.
void unregister_browser_native_hosts();

// Finds installed Chromium browsers (Chrome, Edge, CocCoc, Brave) that exist on disk.
std::vector<DetectedBrowser> detect_installed_chromium_browsers();

// Opens Windows Explorer with `folder_path` highlighted/selected so it can be dragged immediately.
void open_folder_selected_in_explorer(const std::wstring& folder_path);

// Launches `<browser.exe> <browser.ext_url>` and opens Explorer highlighting `ext_dir`.
bool launch_browser_extensions_helper(const DetectedBrowser& browser, const std::wstring& ext_dir);

// Finds the folder containing extension\manifest.json next to the running executable or repo build dir.
std::wstring find_extension_dir_w();

} // namespace opendm
