#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../engine/download_manager.h"
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace opendm::ui {

class ProgressWindow {
public:
    ProgressWindow(HWND owner, DownloadManager& mgr, uint64_t download_id);
    ~ProgressWindow();

    void show();
    void refresh();
    HWND hwnd() const { return hwnd_; }
    uint64_t download_id() const { return download_id_; }

private:
    HWND owner_ = nullptr;
    DownloadManager& mgr_;
    uint64_t download_id_ = 0;
    HWND hwnd_ = nullptr;

    HWND tab_ = nullptr;
    // Tab 0 controls
    HWND lbl_url_k_ = nullptr;
    HWND lbl_url_ = nullptr;
    HWND lbl_status_k_ = nullptr;
    HWND lbl_status_ = nullptr;
    HWND lbl_size_k_ = nullptr;
    HWND lbl_size_ = nullptr;
    HWND lbl_dl_k_ = nullptr;
    HWND lbl_dl_ = nullptr;
    HWND lbl_rate_k_ = nullptr;
    HWND lbl_rate_ = nullptr;
    HWND lbl_eta_k_ = nullptr;
    HWND lbl_eta_ = nullptr;
    HWND lbl_resume_k_ = nullptr;
    HWND lbl_resume_ = nullptr;
    HWND pb_overall_ = nullptr;
    HWND lbl_seg_title_ = nullptr;
    HWND seg_bar_ = nullptr;
    HWND speed_graph_ = nullptr;
    HWND lv_conns_ = nullptr;
    // Tab 1 controls
    HWND chk_limit_ = nullptr;
    HWND ed_limit_ = nullptr;
    HWND btn_apply_limit_ = nullptr;
    // Tab 2 controls
    HWND chk_show_complete_ = nullptr;
    HWND cb_comp_action_ = nullptr;
    // Bottom buttons
    HWND btn_details_ = nullptr;
    HWND btn_pause_ = nullptr;
    HWND btn_cancel_ = nullptr;

    bool details_visible_ = true;
    int active_tab_ = 0;
    DownloadItem cached_item_{};
    std::vector<double> speed_history_;

    void on_create(HWND hwnd);
    void on_tab_change();
    void toggle_details();
    void update_controls(const DownloadItem& item);
    void paint_overall_bar(HWND bar, HDC hdc);
    void paint_segment_bar(HWND bar, HDC hdc);
    void paint_speed_graph(HWND graph, HDC hdc);

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK overallbar_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK segbar_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK speedgraph_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
};

class ProgressWindowManager {
public:
    explicit ProgressWindowManager(DownloadManager& mgr) : mgr_(mgr) {}
    void open_or_focus(HWND owner, uint64_t download_id);
    void refresh_all();
    void close_for(uint64_t download_id);

private:
    DownloadManager& mgr_;
    std::map<uint64_t, std::unique_ptr<ProgressWindow>> windows_;
};

} // namespace opendm::ui
