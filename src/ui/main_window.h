#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include "../engine/download_manager.h"
#include "drop_target.h"
#include "progress_dialog.h"

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace opendm::ui {

struct IpcAddDownloadPayload {
    AddDownloadRequest req;
    bool prompt_dialog = true;
};

struct IpcAddBatchPayload {
    std::vector<std::string> urls;
    std::string referer;
    std::string cookies;
};

class MainWindow {
public:
    explicit MainWindow(DownloadManager& mgr);
    ~MainWindow();

    bool create(int nCmdShow, bool start_minimized, bool smoke_test = false);
    HWND hwnd() const { return hwnd_; }
    void handle_ipc_add_download(IpcAddDownloadPayload* payload);
    void handle_ipc_add_batch(IpcAddBatchPayload* payload);
    void show_and_activate();

private:
    enum class FilterKind {
        All,
        Category,
        Unfinished,
        Finished,
        Queue
    };

    DownloadManager& mgr_;
    HWND hwnd_ = nullptr;
    HWND toolbar_ = nullptr;
    HWND cat_header_ = nullptr;
    HWND tree_ = nullptr;
    HWND search_edit_ = nullptr;
    HWND search_clear_btn_ = nullptr;
    HWND list_ = nullptr;
    HWND statusbar_ = nullptr;
    std::string search_query_;
    uint64_t pending_refresh_id_ = 0;
    int64_t pending_refresh_until_ = 0;

    HIMAGELIST tb_iml_ = nullptr;
    HIMAGELIST tree_iml_ = nullptr;
    HIMAGELIST list_iml_ = nullptr;
    NOTIFYICONDATAW nid_{};
    bool tray_added_ = false;
    bool clipboard_listening_ = false;
    std::string last_clipboard_url_;

    int split_x_ = 225;
    bool dragging_split_ = false;

    FilterKind filter_kind_ = FilterKind::All;
    std::string filter_category_;
    uint32_t filter_queue_id_ = 0;

    int sort_col_ = 0;
    bool sort_asc_ = true;

    std::vector<uint64_t> displayed_ids_;
    std::map<uint64_t, DownloadItem> cached_items_;
    ProgressWindowManager prog_mgr_;
    DropTargetWindow drop_target_;
    bool exiting_ = false;

    void create_menus();
    void create_toolbar();
    void create_statusbar();
    void apply_theme_and_language();
    void rebuild_toolbar_labels();
    void rebuild_column_headers();
    void populate_tree();
    void update_tree_counts();
    void update_toolbar_states();
    void layout_children();
    void refresh_list();
    void update_statusbar();
    void add_tray_icon();
    void remove_tray_icon();
    void update_tray_tooltip();
    void sync_clipboard_and_drop_target();

    std::vector<uint64_t> selected_download_ids() const;
    uint64_t primary_selected_id() const;

    void cmd_add_url(const std::string& prefill_url = "");
    void add_download_with_duplicate_check(AddDownloadRequest req, bool prompt_info_dialog);
    void cmd_add_batch();
    void cmd_import_list();
    void cmd_export_list(bool ef2);
    void cmd_resume_selected();
    void cmd_stop_selected();
    void cmd_delete_selected(bool from_disk);
    void cmd_refresh_address();
    void cmd_open_selected(bool folder_only);
    void cmd_properties();
    void cmd_speed_limiter();
    void cmd_about();
    void show_list_context_menu(POINT pt);
    void show_tray_context_menu();
    void execute_completion_action(CompletionAction act, uint64_t item_id);
    LRESULT handle_list_custom_draw(NMLVCUSTOMDRAW* cd);

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK list_subclass_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                               UINT_PTR uIdSubclass, DWORD_PTR dwRefData);
};

} // namespace opendm::ui
