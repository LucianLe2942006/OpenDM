#include "progress_dialog.h"
#include "resource.h"
#include "theme.h"
#include "ui_helpers.h"
#include "../common/format.h"
#include "../common/i18n.h"
#include "../common/utf8.h"

#include <commctrl.h>
#include <algorithm>
#include <vector>

namespace opendm::ui {

namespace {
constexpr int IDC_PROG_TAB = 501;
constexpr int IDC_PROG_LV = 502;
constexpr int IDC_PROG_CHK_LIMIT = 503;
constexpr int IDC_PROG_ED_LIMIT = 504;
constexpr int IDC_PROG_BTN_LIMIT = 505;
constexpr int IDC_PROG_CHK_COMP = 506;
constexpr int IDC_PROG_CB_ACT = 507;
constexpr int IDC_PROG_BTN_DETAILS = 508;
constexpr int IDC_PROG_BTN_PAUSE = 509;
constexpr int IDC_PROG_BTN_CANCEL = 510;
constexpr UINT_PTR TIMER_PROG_ID = 77;
} // namespace

ProgressWindow::ProgressWindow(HWND owner, DownloadManager& mgr, uint64_t download_id)
    : owner_(owner), mgr_(mgr), download_id_(download_id) {}

ProgressWindow::~ProgressWindow() {
    if (hwnd_ && IsWindow(hwnd_)) {
        DestroyWindow(hwnd_);
    }
}

void ProgressWindow::show() {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = wnd_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_OPENDM_APP));
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_ProgressWnd";
        RegisterClassExW(&wc);

        WNDCLASSEXW obc{};
        obc.cbSize = sizeof(obc);
        obc.lpfnWndProc = overallbar_proc;
        obc.hInstance = GetModuleHandleW(nullptr);
        obc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        obc.lpszClassName = L"OpenDM_OverallBar";
        RegisterClassExW(&obc);

        WNDCLASSEXW sbc{};
        sbc.cbSize = sizeof(sbc);
        sbc.lpfnWndProc = segbar_proc;
        sbc.hInstance = GetModuleHandleW(nullptr);
        sbc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        sbc.lpszClassName = L"OpenDM_SegBar";
        RegisterClassExW(&sbc);

        WNDCLASSEXW sgc{};
        sgc.cbSize = sizeof(sgc);
        sgc.lpfnWndProc = speedgraph_proc;
        sgc.hInstance = GetModuleHandleW(nullptr);
        sgc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        sgc.lpszClassName = L"OpenDM_SpeedGraph";
        RegisterClassExW(&sgc);
        reg = true;
    }

    if (hwnd_ && IsWindow(hwnd_)) {
        ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(hwnd_);
        return;
    }

    hwnd_ = create_dialog_window(owner_, L"OpenDM_ProgressWnd", tr("OpenDM Download Progress", "Tiến trình tải xuống OpenDM"),
                                 494, 482, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, 0, this);
    if (hwnd_) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    }
}

void ProgressWindow::on_create(HWND hwnd) {
    hwnd_ = hwnd;
    int s = scale_dpi(hwnd, 100);
    auto sc = [&](int v) { return MulDiv(v, s, 100); };

    tab_ = CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                           sc(10), sc(8), sc(474), sc(426), hwnd,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PROG_TAB)),
                           GetModuleHandleW(nullptr), nullptr);
    SendMessageW(tab_, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_font(hwnd)), TRUE);

    auto add_tab = [&](int idx, const char* en, const char* vi) {
        std::wstring title = utf8_to_wide(tr(en, vi));
        TCITEMW tie{};
        tie.mask = TCIF_TEXT;
        tie.pszText = const_cast<LPWSTR>(title.c_str());
        TabCtrl_InsertItem(tab_, idx, &tie);
    };
    add_tab(0, "Download status", "Trạng thái tải");
    add_tab(1, "Speed Limiter", "Giới hạn tốc độ");
    add_tab(2, "Options on completion", "Khi hoàn tất");

    // Tab 0 controls — two-column IDM-style telemetry table
    int kx = sc(22), kw = sc(126), vx = sc(152), vw = sc(320);
    HFONT bold_f = get_ui_bold_font(hwnd);
    auto make_key = [&](const std::string& t, int y) {
        HWND h = create_label(hwnd, t, kx, y, kw, sc(18));
        SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(bold_f), TRUE);
        return h;
    };
    lbl_url_k_    = make_key("URL", sc(40));
    lbl_url_      = create_label_ellipsis(hwnd, "", vx, sc(40), vw, sc(18));
    lbl_status_k_ = make_key(tr("Status", "Trạng thái"), sc(60));
    lbl_status_   = create_label_ellipsis(hwnd, "", vx, sc(60), vw, sc(18));
    lbl_size_k_   = make_key(tr("File size", "Dung lượng"), sc(80));
    lbl_size_     = create_label(hwnd, "", vx, sc(80), vw, sc(18));
    lbl_dl_k_     = make_key(tr("Downloaded", "Đã tải"), sc(100));
    lbl_dl_       = create_label(hwnd, "", vx, sc(100), vw, sc(18));
    lbl_rate_k_   = make_key(tr("Transfer rate", "Tốc độ"), sc(120));
    lbl_rate_     = create_label(hwnd, "", vx, sc(120), vw, sc(18));
    lbl_eta_k_    = make_key(tr("Time left", "Còn lại"), sc(140));
    lbl_eta_      = create_label(hwnd, "", vx, sc(140), vw, sc(18));
    lbl_resume_k_ = make_key(tr("Resume capability", "Hỗ trợ tiếp tục"), sc(160));
    lbl_resume_   = create_label(hwnd, "", vx, sc(160), vw, sc(18));

    pb_overall_ = CreateWindowExW(0, L"OpenDM_OverallBar", L"", WS_CHILD | WS_VISIBLE,
                                  sc(22), sc(184), sc(450), sc(20), hwnd, nullptr, GetModuleHandleW(nullptr), this);

    lbl_seg_title_ = create_label(hwnd, tr("Start positions and download progress by connections:",
                                           "Vị trí bắt đầu và tiến trình theo từng kết nối:"),
                                  sc(22), sc(214), sc(450), sc(18));
    seg_bar_ = CreateWindowExW(0, L"OpenDM_SegBar", L"", WS_CHILD | WS_VISIBLE,
                               sc(22), sc(234), sc(450), sc(22), hwnd, nullptr, GetModuleHandleW(nullptr), this);

    speed_graph_ = CreateWindowExW(0, L"OpenDM_SpeedGraph", L"", WS_CHILD | WS_VISIBLE,
                                   sc(22), sc(262), sc(450), sc(42), hwnd, nullptr, GetModuleHandleW(nullptr), this);

    lv_conns_ = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_NOSORTHEADER,
                                sc(22), sc(310), sc(450), sc(114), hwnd,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PROG_LV)),
                                GetModuleHandleW(nullptr), nullptr);
    ListView_SetExtendedListViewStyle(lv_conns_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);
    SendMessageW(lv_conns_, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_font(hwnd)), TRUE);

    auto add_col = [&](int col, const char* en, const char* vi, int wpx, int fmt) {
        std::wstring name = utf8_to_wide(tr(en, vi));
        LVCOLUMNW lvc{};
        lvc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        lvc.fmt = fmt;
        lvc.pszText = const_cast<LPWSTR>(name.c_str());
        lvc.cx = sc(wpx);
        ListView_InsertColumn(lv_conns_, col, &lvc);
    };
    add_col(0, "N.", "STT", 36, LVCFMT_CENTER);
    add_col(1, "Downloaded", "Đã tải", 104, LVCFMT_RIGHT);
    add_col(2, "Rate", "Tốc độ", 86, LVCFMT_RIGHT);
    add_col(3, "Info", "Thông tin", 198, LVCFMT_LEFT);

    // Tab 1: Speed Limiter
    DownloadItem item;
    mgr_.get_download(download_id_, item);
    chk_limit_ = create_checkbox(hwnd, tr("Use Speed Limiter for this download", "Giới hạn tốc độ cho lượt tải này"), sc(24), sc(48), sc(320), sc(20),
                                 IDC_PROG_CHK_LIMIT, item.speed_limit_kbps > 0);
    ed_limit_ = create_edit(hwnd, std::to_string(item.speed_limit_kbps > 0 ? item.speed_limit_kbps : 500),
                            sc(24), sc(78), sc(100), sc(22), IDC_PROG_ED_LIMIT, ES_NUMBER);
    btn_apply_limit_ = create_button(hwnd, tr("Apply (KB/s)", "Áp dụng (KB/s)"), sc(134), sc(76), sc(116), sc(25), IDC_PROG_BTN_LIMIT);

    // Tab 2: Options on completion
    chk_show_complete_ = create_checkbox(hwnd, tr("Show Download Complete dialog", "Hiện hộp thoại Tải xuống hoàn tất"), sc(24), sc(48), sc(280), sc(20),
                                         IDC_PROG_CHK_COMP, item.show_complete_dialog);
    cb_comp_action_ = create_combo(hwnd, sc(24), sc(80), sc(240), sc(140), IDC_PROG_CB_ACT, true);
    SendMessageW(cb_comp_action_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Do nothing", "Không làm gì")).c_str()));
    SendMessageW(cb_comp_action_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Open downloaded file", "Mở tệp đã tải")).c_str()));
    SendMessageW(cb_comp_action_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Exit OpenDM", "Thoát OpenDM")).c_str()));
    SendMessageW(cb_comp_action_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Sleep computer", "Ngủ máy tính")).c_str()));
    SendMessageW(cb_comp_action_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Shut down computer", "Tắt máy tính")).c_str()));
    SendMessageW(cb_comp_action_, CB_SETCURSEL, static_cast<int>(item.completion_action), 0);

    // Bottom buttons
    btn_details_ = create_button(hwnd, tr("<< Hide details", "<< Ẩn chi tiết"), sc(12), sc(444), sc(124), sc(26), IDC_PROG_BTN_DETAILS);
    btn_pause_ = create_button(hwnd, tr("Pause", "Tạm dừng"), sc(292), sc(444), sc(92), sc(26), IDC_PROG_BTN_PAUSE, true);
    btn_cancel_ = create_button(hwnd, tr("Cancel", "Hủy"), sc(392), sc(444), sc(92), sc(26), IDC_PROG_BTN_CANCEL);

    apply_window_theme(hwnd, true);
    apply_dialog_controls_theme(hwnd);
    for (HWND hk : {lbl_url_k_, lbl_status_k_, lbl_size_k_, lbl_dl_k_, lbl_rate_k_, lbl_eta_k_, lbl_resume_k_}) {
        if (hk) SendMessageW(hk, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_bold_font(hwnd)), TRUE);
    }
    on_tab_change();
    refresh();
    SetTimer(hwnd, TIMER_PROG_ID, 250, nullptr);
}

void ProgressWindow::on_tab_change() {
    active_tab_ = TabCtrl_GetCurSel(tab_);
    auto show_tab0 = (active_tab_ == 0) ? SW_SHOW : SW_HIDE;
    auto show_det = (active_tab_ == 0 && details_visible_) ? SW_SHOW : SW_HIDE;
    auto show_tab1 = (active_tab_ == 1) ? SW_SHOW : SW_HIDE;
    auto show_tab2 = (active_tab_ == 2) ? SW_SHOW : SW_HIDE;

    for (HWND h : {lbl_url_k_, lbl_url_, lbl_status_k_, lbl_status_, lbl_size_k_, lbl_size_,
                   lbl_dl_k_, lbl_dl_, lbl_rate_k_, lbl_rate_, lbl_eta_k_, lbl_eta_,
                   lbl_resume_k_, lbl_resume_, pb_overall_}) {
        ShowWindow(h, show_tab0);
    }
    for (HWND h : {lbl_seg_title_, seg_bar_, speed_graph_, lv_conns_}) {
        ShowWindow(h, show_det);
    }
    for (HWND h : {chk_limit_, ed_limit_, btn_apply_limit_}) {
        ShowWindow(h, show_tab1);
    }
    for (HWND h : {chk_show_complete_, cb_comp_action_}) {
        ShowWindow(h, show_tab2);
    }
}

void ProgressWindow::toggle_details() {
    details_visible_ = !details_visible_;
    set_window_text_utf8(btn_details_, details_visible_
                                           ? tr("<< Hide details", "<< Ẩn chi tiết")
                                           : tr("Show details >>", "Hiện chi tiết >>"));
    int s = scale_dpi(hwnd_, 100);
    auto sc = [&](int v) { return MulDiv(v, s, 100); };
    RECT wr{};
    GetWindowRect(hwnd_, &wr);
    int ch_px = details_visible_ ? sc(482) : sc(270);
    RECT adj{0, 0, sc(494), ch_px};
    AdjustWindowRectEx(&adj, static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE)), FALSE,
                       static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE)));
    int w = wr.right - wr.left;
    int h = adj.bottom - adj.top;
    int tab_h = details_visible_ ? sc(426) : sc(214);
    int btn_y = details_visible_ ? sc(444) : sc(232);
    SetWindowPos(tab_, nullptr, 0, 0, sc(474), tab_h, SWP_NOMOVE | SWP_NOZORDER);
    SetWindowPos(btn_details_, nullptr, sc(12), btn_y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    SetWindowPos(btn_pause_, nullptr, sc(292), btn_y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    SetWindowPos(btn_cancel_, nullptr, sc(392), btn_y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    SetWindowPos(hwnd_, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER);
    on_tab_change();
}

void ProgressWindow::refresh() {
    if (!hwnd_ || !IsWindow(hwnd_)) return;
    DownloadItem item;
    if (!mgr_.get_download(download_id_, item)) return;
    cached_item_ = item;
    if (item.status == DownloadStatus::Downloading) {
        speed_history_.push_back(item.current_speed_bps);
        if (speed_history_.size() > 60) {
            speed_history_.erase(speed_history_.begin(), speed_history_.begin() + (speed_history_.size() - 60));
        }
    }
    update_controls(item);
}

void ProgressWindow::update_controls(const DownloadItem& item) {
    set_window_text_utf8(hwnd_, item.filename + " - OpenDM");
    std::string disp_url = !item.final_url.empty() ? item.final_url : item.url;
    set_window_text_utf8(lbl_url_, disp_url);

    std::string st_txt = status_to_localized_string(item.status);
    if (!item.error_message.empty()) st_txt += " (" + item.error_message + ")";
    set_window_text_utf8(lbl_status_, st_txt);

    std::string size_str = item.is_hls
                               ? (item.status == DownloadStatus::Completed ? format_bytes(item.total_size)
                                                                            : std::to_string(item.total_size) + tr(" segments", " phân đoạn"))
                               : (item.total_size > 0 ? format_bytes(item.total_size) : tr("Unknown", "Không rõ"));
    std::string dl_str = item.is_hls && item.status != DownloadStatus::Completed
                             ? (std::to_string(item.downloaded_size) + " / " + std::to_string(item.total_size) + tr(" segs", " đoạn"))
                             : format_bytes(item.downloaded_size);
    if (!item.is_hls && item.total_size > 0) {
        double pct = (static_cast<double>(item.downloaded_size) * 100.0) / static_cast<double>(item.total_size);
        char pbuf[32];
        std::snprintf(pbuf, sizeof(pbuf), " (%.1f%%)", std::min(100.0, pct));
        dl_str += pbuf;
    }

    set_window_text_utf8(lbl_size_, size_str);
    set_window_text_utf8(lbl_dl_, dl_str);
    set_window_text_utf8(lbl_rate_, format_speed(item.current_speed_bps));
    set_window_text_utf8(lbl_eta_, item.eta_seconds >= 0 ? format_eta(item.eta_seconds) : "--");
    set_window_text_utf8(lbl_resume_, item.resumable ? tr("Yes", "Có") : tr("No", "Không"));

    if (pb_overall_) InvalidateRect(pb_overall_, nullptr, FALSE);

    bool active = (item.status == DownloadStatus::Downloading || item.status == DownloadStatus::Probing);
    set_window_text_utf8(btn_pause_, active
                                         ? tr("Pause", "Tạm dừng")
                                         : (item.status == DownloadStatus::Completed ? tr("Close", "Đóng") : tr("Resume", "Tiếp tục")));
    if (btn_cancel_) {
        bool cancellable = (item.status == DownloadStatus::Downloading ||
                            item.status == DownloadStatus::Probing ||
                            item.status == DownloadStatus::Queued);
        set_window_text_utf8(btn_cancel_, cancellable ? tr("Cancel", "Hủy") : tr("Close", "Đóng"));
    }

    if (details_visible_ && active_tab_ == 0) {
        InvalidateRect(seg_bar_, nullptr, FALSE);
        if (speed_graph_) InvalidateRect(speed_graph_, nullptr, FALSE);

        int cur_count = ListView_GetItemCount(lv_conns_);
        int target_count = static_cast<int>(item.segments.size());
        if (cur_count != target_count) {
            ListView_DeleteAllItems(lv_conns_);
            for (int i = 0; i < target_count; ++i) {
                LVITEMW lvi{};
                lvi.mask = LVIF_TEXT;
                lvi.iItem = i;
                std::wstring nstr = std::to_wstring(item.segments[static_cast<size_t>(i)].id);
                lvi.pszText = const_cast<LPWSTR>(nstr.c_str());
                ListView_InsertItem(lv_conns_, &lvi);
            }
        }
        for (int i = 0; i < target_count; ++i) {
            const auto& seg = item.segments[static_cast<size_t>(i)];
            std::wstring dls = item.is_hls ? utf8_to_wide(seg.downloaded ? tr("Done", "Xong") : tr("Pending", "Chờ"))
                                           : utf8_to_wide(format_bytes(seg.downloaded));
            std::wstring rate = (seg.speed_bps > 0.5 && item.status == DownloadStatus::Downloading)
                                    ? utf8_to_wide(format_speed(seg.speed_bps))
                                    : L"";
            std::wstring inf = utf8_to_wide(seg.status_text);
            ListView_SetItemText(lv_conns_, i, 1, const_cast<LPWSTR>(dls.c_str()));
            ListView_SetItemText(lv_conns_, i, 2, const_cast<LPWSTR>(rate.c_str()));
            ListView_SetItemText(lv_conns_, i, 3, const_cast<LPWSTR>(inf.c_str()));
        }
    }
}

void ProgressWindow::paint_overall_bar(HWND bar, HDC hdc) {
    RECT rc{};
    GetClientRect(bar, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    const auto& th = active_theme();
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);

    HBRUSH bg = CreateSolidBrush(th.seg_track);
    FillRect(mem, &rc, bg);
    DeleteObject(bg);

    double pct = 0.0;
    if (cached_item_.status == DownloadStatus::Completed) {
        pct = 100.0;
    } else if (cached_item_.total_size > 0) {
        pct = std::min(100.0, (static_cast<double>(cached_item_.downloaded_size) * 100.0) /
                              static_cast<double>(cached_item_.total_size));
    }

    RECT inner{1, 1, std::max(1, w - 1), std::max(1, h - 1)};
    int inner_w = inner.right - inner.left;
    int fill_w = static_cast<int>((pct / 100.0) * inner_w);
    if (fill_w > 0) {
        COLORREF hi = th.seg_active_hi;
        COLORREF lo = th.seg_active_lo;
        if (cached_item_.status == DownloadStatus::Completed) {
            hi = th.seg_done_hi;
            lo = th.seg_done_lo;
        } else if (cached_item_.status == DownloadStatus::Paused) {
            hi = RGB(251, 191, 36);
            lo = th.progress_paused;
        } else if (cached_item_.status == DownloadStatus::Error) {
            hi = RGB(248, 113, 113);
            lo = th.progress_error;
        }
        int mid_y = inner.top + (inner.bottom - inner.top) / 2;
        RECT r_top{inner.left, inner.top, inner.left + fill_w, mid_y};
        RECT r_bot{inner.left, mid_y, inner.left + fill_w, inner.bottom};
        HBRUSH bh = CreateSolidBrush(hi);
        HBRUSH bl = CreateSolidBrush(lo);
        FillRect(mem, &r_top, bh);
        FillRect(mem, &r_bot, bl);
        DeleteObject(bh);
        DeleteObject(bl);
    }

    char pbuf[48]{};
    if (cached_item_.total_size > 0 || cached_item_.status == DownloadStatus::Completed) {
        std::snprintf(pbuf, sizeof(pbuf), "%.1f%%", pct);
    } else {
        std::snprintf(pbuf, sizeof(pbuf), "%s", status_to_localized_string(cached_item_.status));
    }
    std::wstring wtxt = utf8_to_wide(pbuf);
    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, (pct >= 45.0) ? RGB(255, 255, 255) : th.text);
    HFONT old_f = static_cast<HFONT>(SelectObject(mem, get_ui_bold_font(bar)));
    DrawTextW(mem, wtxt.c_str(), -1, &inner, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(mem, old_f);

    HBRUSH border = CreateSolidBrush(th.seg_border);
    FrameRect(mem, &rc, border);
    DeleteObject(border);

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

LRESULT CALLBACK ProgressWindow::overallbar_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<ProgressWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT && self) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        self->paint_overall_bar(hwnd, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void ProgressWindow::paint_segment_bar(HWND bar, HDC hdc) {
    RECT rc{};
    GetClientRect(bar, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    const auto& th = active_theme();
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);

    HBRUSH bg = CreateSolidBrush(th.seg_track);
    FillRect(mem, &rc, bg);
    DeleteObject(bg);

    RECT inner{1, 1, std::max(1, w - 1), std::max(1, h - 1)};
    int inner_w = inner.right - inner.left;

    if (cached_item_.total_size > 0 && !cached_item_.segments.empty() && inner_w > 0) {
        HBRUSH fill_hi = CreateSolidBrush(th.seg_active_hi);
        HBRUSH fill_lo = CreateSolidBrush(th.seg_active_lo);
        HBRUSH done_hi = CreateSolidBrush(th.seg_done_hi);
        HBRUSH done_lo = CreateSolidBrush(th.seg_done_lo);
        HPEN sep_pen = CreatePen(PS_SOLID, 1, th.surface_bg);
        HGDIOBJ old_pen = SelectObject(mem, sep_pen);

        int mid_y = inner.top + (inner.bottom - inner.top) / 2;
        auto fill_two_tone = [&](int x_a, int x_b, bool is_done) {
            if (x_b <= x_a) return;
            RECT r_top{x_a, inner.top, x_b, mid_y};
            RECT r_bot{x_a, mid_y, x_b, inner.bottom};
            FillRect(mem, &r_top, is_done ? done_hi : fill_hi);
            FillRect(mem, &r_bot, is_done ? done_lo : fill_lo);
        };

        for (const auto& seg : cached_item_.segments) {
            int x0 = inner.left, x1 = inner.right;
            if (cached_item_.is_hls) {
                size_t n = cached_item_.segments.size();
                x0 = inner.left + static_cast<int>((seg.start * static_cast<uint64_t>(inner_w)) / n);
                x1 = inner.left + static_cast<int>(((seg.start + 1) * static_cast<uint64_t>(inner_w)) / n);
                if (seg.downloaded > 0) {
                    fill_two_tone(x0, std::max(x0 + 1, x1), true);
                }
            } else {
                uint64_t tot = cached_item_.total_size;
                uint64_t seg_end = (seg.end == UINT64_MAX) ? (tot - 1) : seg.end;
                x0 = inner.left + static_cast<int>((seg.start * static_cast<uint64_t>(inner_w)) / tot);
                x1 = inner.left + static_cast<int>(((seg_end + 1) * static_cast<uint64_t>(inner_w)) / tot);
                uint64_t seg_len = (seg_end >= seg.start) ? (seg_end - seg.start + 1) : 1;
                uint64_t dl = std::min(seg.downloaded, seg_len);
                int fill_w = static_cast<int>((dl * static_cast<uint64_t>(std::max(1, x1 - x0))) / seg_len);
                fill_two_tone(x0, x0 + fill_w, dl >= seg_len);
            }
            if (x0 > inner.left) {
                MoveToEx(mem, x0, inner.top, nullptr);
                LineTo(mem, x0, inner.bottom);
            }
        }

        SelectObject(mem, old_pen);
        DeleteObject(sep_pen);
        DeleteObject(fill_hi);
        DeleteObject(fill_lo);
        DeleteObject(done_hi);
        DeleteObject(done_lo);
    }

    HBRUSH border = CreateSolidBrush(th.seg_border);
    FrameRect(mem, &rc, border);
    DeleteObject(border);

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

LRESULT CALLBACK ProgressWindow::segbar_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<ProgressWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT && self) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        self->paint_segment_bar(hwnd, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void ProgressWindow::paint_speed_graph(HWND graph, HDC hdc) {
    RECT rc{};
    GetClientRect(graph, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    const auto& th = active_theme();
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);

    HBRUSH bg = CreateSolidBrush(th.seg_track);
    FillRect(mem, &rc, bg);
    DeleteObject(bg);

    double peak = 1024.0;
    for (double v : speed_history_) {
        if (v > peak) peak = v;
    }

    int pad = 3;
    int gw = std::max(1, w - pad * 2);
    int gh = std::max(1, h - pad * 2);

    HPEN guide_pen = CreatePen(PS_DOT, 1, th.border);
    HGDIOBJ old_gp = SelectObject(mem, guide_pen);
    int mid_y = pad + gh / 2;
    MoveToEx(mem, pad, mid_y, nullptr);
    LineTo(mem, pad + gw, mid_y);
    SelectObject(mem, old_gp);
    DeleteObject(guide_pen);

    if (speed_history_.size() >= 2) {
        size_t n = speed_history_.size();
        std::vector<POINT> pts(n + 2);
        for (size_t i = 0; i < n; ++i) {
            int x = pad + static_cast<int>((i * static_cast<size_t>(gw)) / (n - 1));
            double frac = std::min(1.0, std::max(0.0, speed_history_[i] / peak));
            int y = pad + gh - static_cast<int>(frac * gh);
            pts[i] = POINT{x, y};
        }
        pts[n] = POINT{pad + gw, pad + gh};
        pts[n + 1] = POINT{pad, pad + gh};

        HBRUSH fill_br = CreateSolidBrush(th.accent_soft);
        HPEN no_pen = CreatePen(PS_NULL, 0, 0);
        HGDIOBJ old_b = SelectObject(mem, fill_br);
        HGDIOBJ old_p = SelectObject(mem, no_pen);
        Polygon(mem, pts.data(), static_cast<int>(pts.size()));
        SelectObject(mem, old_b);
        SelectObject(mem, old_p);
        DeleteObject(fill_br);
        DeleteObject(no_pen);

        HPEN line_pen = CreatePen(PS_SOLID, 2, th.accent);
        old_p = SelectObject(mem, line_pen);
        Polyline(mem, pts.data(), static_cast<int>(n));
        SelectObject(mem, old_p);
        DeleteObject(line_pen);
    }

    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, th.text_muted);
    HFONT old_f = static_cast<HFONT>(SelectObject(mem, get_ui_font(graph)));
    std::wstring lbl = utf8_to_wide(std::string(tr("Speed Peak: ", "Đỉnh tốc độ: ")) + format_speed(peak));
    RECT trc{pad + 4, pad, w - pad - 4, h - pad};
    DrawTextW(mem, lbl.c_str(), -1, &trc, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(mem, old_f);

    HBRUSH border = CreateSolidBrush(th.seg_border);
    FrameRect(mem, &rc, border);
    DeleteObject(border);

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

LRESULT CALLBACK ProgressWindow::speedgraph_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<ProgressWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT && self) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        self->paint_speed_graph(hwnd, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK ProgressWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<ProgressWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<ProgressWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->on_create(hwnd);
            return 0;
        }
        case WM_ERASEBKGND:
            if (handle_themed_erase_bkgnd(hwnd, reinterpret_cast<HDC>(wp), false)) return 1;
            break;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
            if (self) {
                return handle_themed_ctlcolor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp), self->tab_);
            }
            break;
        case WM_TIMER:
            if (self && wp == TIMER_PROG_ID) self->refresh();
            return 0;
        case WM_NOTIFY:
            if (self) {
                auto* hdr = reinterpret_cast<NMHDR*>(lp);
                if (hdr && hdr->idFrom == IDC_PROG_TAB && hdr->code == TCN_SELCHANGE) {
                    self->on_tab_change();
                }
            }
            return 0;
        case WM_COMMAND:
            if (!self) break;
            switch (LOWORD(wp)) {
                case IDC_PROG_BTN_DETAILS:
                    self->toggle_details();
                    return 0;
                case IDC_PROG_BTN_PAUSE: {
                    DownloadItem cur;
                    if (self->mgr_.get_download(self->download_id_, cur)) {
                        if (cur.status == DownloadStatus::Completed) {
                            DestroyWindow(hwnd);
                            return 0;
                        }
                        if (cur.status == DownloadStatus::Downloading || cur.status == DownloadStatus::Probing) {
                            EnableWindow(self->btn_pause_, FALSE);
                            EnableWindow(self->btn_cancel_, FALSE);
                            self->mgr_.pause_download(self->download_id_, true);
                            EnableWindow(self->btn_pause_, TRUE);
                            EnableWindow(self->btn_cancel_, TRUE);
                        } else {
                            self->mgr_.start_download(self->download_id_);
                        }
                        self->refresh();
                    }
                    return 0;
                }
                case IDC_PROG_BTN_CANCEL: {
                    DownloadItem cur;
                    if (self->mgr_.get_download(self->download_id_, cur) &&
                        (cur.status == DownloadStatus::Downloading ||
                         cur.status == DownloadStatus::Probing ||
                         cur.status == DownloadStatus::Queued)) {
                        EnableWindow(self->btn_pause_, FALSE);
                        EnableWindow(self->btn_cancel_, FALSE);
                        self->mgr_.pause_download(self->download_id_, false);
                    }
                    DestroyWindow(hwnd);
                    return 0;
                }
                case IDC_PROG_BTN_LIMIT:
                case IDC_PROG_CHK_LIMIT: {
                    bool en = (SendMessageW(self->chk_limit_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    uint64_t kbps = std::strtoull(get_window_text_utf8(self->ed_limit_).c_str(), nullptr, 10);
                    self->mgr_.set_item_speed_limit(self->download_id_, en ? kbps : 0);
                    return 0;
                }
                case IDC_PROG_CHK_COMP:
                case IDC_PROG_CB_ACT: {
                    bool show_c = (SendMessageW(self->chk_show_complete_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    int act = static_cast<int>(SendMessageW(self->cb_comp_action_, CB_GETCURSEL, 0, 0));
                    if (act < 0) act = 0;
                    self->mgr_.set_item_completion_options(self->download_id_, static_cast<CompletionAction>(act), show_c);
                    return 0;
                }
            }
            break;
        case WM_DESTROY:
            KillTimer(hwnd, TIMER_PROG_ID);
            if (self) self->hwnd_ = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void ProgressWindowManager::open_or_focus(HWND owner, uint64_t download_id) {
    auto it = windows_.find(download_id);
    if (it != windows_.end()) {
        if (it->second->hwnd() && IsWindow(it->second->hwnd())) {
            it->second->show();
            return;
        }
        windows_.erase(it);
    }
    auto pw = std::make_unique<ProgressWindow>(owner, mgr_, download_id);
    pw->show();
    windows_[download_id] = std::move(pw);
}

void ProgressWindowManager::refresh_all() {
    for (auto it = windows_.begin(); it != windows_.end();) {
        if (!it->second->hwnd() || !IsWindow(it->second->hwnd())) {
            it = windows_.erase(it);
        } else {
            it->second->refresh();
            ++it;
        }
    }
}

void ProgressWindowManager::close_for(uint64_t download_id) {
    windows_.erase(download_id);
}

} // namespace opendm::ui
