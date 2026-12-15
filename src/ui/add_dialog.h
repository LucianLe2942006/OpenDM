#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../common/types.h"
#include "../engine/download_manager.h"
#include <string>
#include <vector>

namespace opendm::ui {

// Shows "Enter new address to download" prompt; returns true if user clicked OK with valid URL
bool show_add_url_prompt(HWND owner, std::string& out_url);

// Shows IDM-style "Download File Info" dialog with async probe, Save As, Category, Description,
// "Download Later" and "Start Download".
bool show_download_info_dialog(HWND owner, DownloadManager& mgr, const AddDownloadRequest& initial,
                               AddDownloadRequest& out_req, bool& out_start_now);

// Shows Batch Download dialog supporting [01-99] / [a-z] wildcards and live preview.
bool show_batch_download_dialog(HWND owner, const AppSettings& settings,
                                std::vector<std::string>& out_urls, std::string& out_save_dir,
                                bool& out_start_later);

// Shows Refresh Download Address dialog for expired links.
bool show_refresh_address_dialog(HWND owner, const DownloadItem& item, std::string& out_new_url);

enum class RefreshAddressChoice {
    Cancel = 0,
    ManualUrl = 1,
    AutoCaptureBrowser = 2
};

RefreshAddressChoice show_refresh_address_dialog_ex(HWND owner, const DownloadItem& item, std::string& out_new_url);

enum class DuplicateAction {
    Cancel = 0,
    ResumeOrOpen = 1,
    AutoRename = 2,
    Overwrite = 3
};

DuplicateAction show_duplicate_download_dialog(HWND owner, const DownloadItem& existing);

bool show_link_picker_dialog(HWND owner,
                             const AppSettings& settings,
                             const std::vector<QueueConfig>& queues,
                             const std::vector<std::string>& input_urls,
                             std::vector<std::string>& out_selected_urls,
                             std::string& out_save_dir,
                             uint32_t& out_queue_id,
                             bool& out_start_now);

// Shows Global Speed Limiter quick prompt.
bool show_speed_limiter_dialog(HWND owner, bool& in_out_enabled, uint64_t& in_out_kbps);

// Shows IDM-style confirmation dialog before deleting one or more downloads.
bool show_confirm_delete_dialog(HWND owner, const std::vector<DownloadItem>& items, bool& in_out_delete_from_disk);

} // namespace opendm::ui
