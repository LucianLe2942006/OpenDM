#include "scheduler_dialog.h"
#include "theme.h"
#include "ui_helpers.h"
#include "../common/format.h"
#include "../common/i18n.h"
#include "../common/utf8.h"

#include <commctrl.h>
#include <cstdio>

namespace opendm::ui {

namespace {
struct SchedDlgState {
    DownloadManager* mgr = nullptr;
    std::vector<QueueConfig> queues;
    std::vector<DownloadItem> all_items;
    int sel_q = 0;

    HWND lb_queues = nullptr;
    HWND chk_start = nullptr;
    HWND ed_start_hm = nullptr;
    HWND chk_stop = nullptr;
    HWND ed_stop_hm = nullptr;
    HWND ed_conc = nullptr;
    HWND cb_action = nullptr;
    HWND lv_items = nullptr;
    bool done = false;
};

static std::string fmt_hm(int h, int m) {
    char b[16];
    std::snprintf(b, sizeof(b), "%02d:%02d", h, m);
    return b;
}

static void parse_hm(const std::string& s, int& h, int& m) {
    int hh = 0, mm = 0;
    if (std::sscanf(s.c_str(), "%d:%d", &hh, &mm) == 2) {
        if (hh >= 0 && hh <= 23) h = hh;
        if (mm >= 0 && mm <= 59) m = mm;
    }
}

static void load_selected_queue_ui(SchedDlgState* st) {
    if (st->sel_q < 0 || static_cast<size_t>(st->sel_q) >= st->queues.size()) return;
    const auto& q = st->queues[static_cast<size_t>(st->sel_q)];
    SendMessageW(st->chk_start, BM_SETCHECK, q.schedule_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    set_window_text_utf8(st->ed_start_hm, fmt_hm(q.start_hour, q.start_minute));
    SendMessageW(st->chk_stop, BM_SETCHECK, q.stop_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    set_window_text_utf8(st->ed_stop_hm, fmt_hm(q.stop_hour, q.stop_minute));
    set_window_text_utf8(st->ed_conc, std::to_string(q.max_concurrent));
    SendMessageW(st->cb_action, CB_SETCURSEL, static_cast<int>(q.on_complete_action), 0);

    ListView_DeleteAllItems(st->lv_items);
    if (HWND hDel = GetDlgItem(GetParent(st->lv_items), 903)) {
        EnableWindow(hDel, q.id > 2 ? TRUE : FALSE);
    }
    int row = 0;
    for (uint64_t id : q.item_ids) {
        for (const auto& d : st->all_items) {
            if (d.id == id && d.queue_id == q.id) {
                LVITEMW lvi{};
                lvi.mask = LVIF_TEXT | LVIF_PARAM;
                lvi.iItem = row;
                lvi.lParam = static_cast<LPARAM>(d.id);
                std::wstring fn = utf8_to_wide(d.filename);
                lvi.pszText = const_cast<LPWSTR>(fn.c_str());
                ListView_InsertItem(st->lv_items, &lvi);
                std::wstring st_s = utf8_to_wide(status_to_localized_string(d.status));
                ListView_SetItemText(st->lv_items, row, 1, const_cast<LPWSTR>(st_s.c_str()));
                ++row;
                break;
            }
        }
    }
}

static void save_selected_queue_from_ui(SchedDlgState* st) {
    if (st->sel_q < 0 || static_cast<size_t>(st->sel_q) >= st->queues.size()) return;
    auto& q = st->queues[static_cast<size_t>(st->sel_q)];
    q.schedule_enabled = (SendMessageW(st->chk_start, BM_GETCHECK, 0, 0) == BST_CHECKED);
    parse_hm(get_window_text_utf8(st->ed_start_hm), q.start_hour, q.start_minute);
    q.stop_enabled = (SendMessageW(st->chk_stop, BM_GETCHECK, 0, 0) == BST_CHECKED);
    parse_hm(get_window_text_utf8(st->ed_stop_hm), q.stop_hour, q.stop_minute);
    q.max_concurrent = std::max(1, std::atoi(get_window_text_utf8(st->ed_conc).c_str()));
    int act = static_cast<int>(SendMessageW(st->cb_action, CB_GETCURSEL, 0, 0));
    if (act >= 0) q.on_complete_action = static_cast<CompletionAction>(act);
    st->mgr->update_queue(q);
}

LRESULT CALLBACK sched_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<SchedDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<SchedDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

            int s = scale_dpi(hwnd, 100);
            auto sc = [&](int v) { return MulDiv(v, s, 100); };

            create_label(hwnd, tr("Queues:", "Hàng đợi:"), sc(12), sc(10), sc(120), sc(18));
            st->lb_queues = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                            WS_CHILD | WS_VISIBLE | LBS_NOTIFY | WS_VSCROLL,
                                            sc(12), sc(30), sc(160), sc(240), hwnd,
                                            reinterpret_cast<HMENU>(901), GetModuleHandleW(nullptr), nullptr);
            SendMessageW(st->lb_queues, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_font(hwnd)), TRUE);
            for (const auto& q : st->queues) {
                SendMessageW(st->lb_queues, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(category_to_localized_label(q.name)).c_str()));
            }
            SendMessageW(st->lb_queues, LB_SETCURSEL, 0, 0);

            create_button(hwnd, tr("New Queue", "Hàng đợi mới"), sc(12), sc(278), sc(84), sc(24), 902);
            create_button(hwnd, tr("Delete", "Xóa"), sc(100), sc(278), sc(72), sc(24), 903);

            create_groupbox(hwnd, tr("Schedule && Queue Settings", "Lịch biểu && Cài đặt hàng đợi"), sc(184), sc(10), sc(348), sc(136));
            st->chk_start = create_checkbox(hwnd, tr("Start download at (HH:MM):", "Bắt đầu tải lúc (HH:MM):"), sc(198), sc(32), sc(184), sc(20), 910);
            st->ed_start_hm = create_edit(hwnd, "00:00", sc(390), sc(30), sc(70), sc(22), 911);
            st->chk_stop = create_checkbox(hwnd, tr("Stop download at (HH:MM):", "Dừng tải lúc (HH:MM):"), sc(198), sc(60), sc(184), sc(20), 912);
            st->ed_stop_hm = create_edit(hwnd, "06:00", sc(390), sc(58), sc(70), sc(22), 913);

            create_label(hwnd, tr("Max concurrent files:", "Số tệp tải đồng thời tối đa:"), sc(198), sc(88), sc(176), sc(18));
            st->ed_conc = create_edit(hwnd, "4", sc(390), sc(85), sc(70), sc(22), 914, ES_NUMBER);

            create_label(hwnd, tr("On queue complete:", "Khi hoàn tất hàng đợi:"), sc(198), sc(116), sc(130), sc(18));
            st->cb_action = create_combo(hwnd, sc(332), sc(113), sc(186), sc(120), 915, true);
            SendMessageW(st->cb_action, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Do nothing", "Không làm gì")).c_str()));
            SendMessageW(st->cb_action, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Open file", "Mở tệp")).c_str()));
            SendMessageW(st->cb_action, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Exit OpenDM", "Thoát OpenDM")).c_str()));
            SendMessageW(st->cb_action, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Sleep computer", "Đưa máy vào chế độ ngủ")).c_str()));
            SendMessageW(st->cb_action, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Shut down computer", "Tắt máy tính")).c_str()));

            create_label(hwnd, tr("Files in Queue:", "Các tệp trong hàng đợi:"), sc(184), sc(154), sc(160), sc(18));
            st->lv_items = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                           WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL,
                                           sc(184), sc(174), sc(348), sc(128), hwnd,
                                           reinterpret_cast<HMENU>(920), GetModuleHandleW(nullptr), nullptr);
            ListView_SetExtendedListViewStyle(st->lv_items, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
            SendMessageW(st->lv_items, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_font(hwnd)), TRUE);
            std::wstring col1 = utf8_to_wide(tr("File", "Tệp"));
            std::wstring col2 = utf8_to_wide(tr("Status", "Trạng thái"));
            LVCOLUMNW c1{}; c1.mask = LVCF_TEXT | LVCF_WIDTH; c1.pszText = const_cast<LPWSTR>(col1.c_str()); c1.cx = sc(248);
            ListView_InsertColumn(st->lv_items, 0, &c1);
            LVCOLUMNW c2{}; c2.mask = LVCF_TEXT | LVCF_WIDTH; c2.pszText = const_cast<LPWSTR>(col2.c_str()); c2.cx = sc(96);
            ListView_InsertColumn(st->lv_items, 1, &c2);

            create_button(hwnd, tr("Move Up", "Lên"), sc(184), sc(310), sc(74), sc(26), 921);
            create_button(hwnd, tr("Move Down", "Xuống"), sc(264), sc(310), sc(82), sc(26), 922);
            create_button(hwnd, tr("Start Now", "Chạy ngay"), sc(12), sc(310), sc(78), sc(26), 923);
            create_button(hwnd, tr("Stop", "Dừng"), sc(94), sc(310), sc(78), sc(26), 924);
            create_button(hwnd, tr("Apply", "Áp dụng"), sc(368), sc(310), sc(78), sc(26), 925);
            create_button(hwnd, tr("Close", "Đóng"), sc(454), sc(310), sc(78), sc(26), IDOK, true);

            apply_window_theme(hwnd, true);
            apply_dialog_controls_theme(hwnd);
            load_selected_queue_ui(st);
            return 0;
        }
        case WM_ERASEBKGND:
            if (handle_themed_erase_bkgnd(hwnd, reinterpret_cast<HDC>(wp), false)) return 1;
            break;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
            return handle_themed_ctlcolor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        case WM_COMMAND:
            if (!st) break;
            switch (LOWORD(wp)) {
                case 901:
                    if (HIWORD(wp) == LBN_SELCHANGE) {
                        save_selected_queue_from_ui(st);
                        st->sel_q = static_cast<int>(SendMessageW(st->lb_queues, LB_GETCURSEL, 0, 0));
                        load_selected_queue_ui(st);
                    }
                    return 0;
                case 902: {
                    uint32_t new_id = st->mgr->create_queue("Custom Queue " + std::to_string(st->queues.size() + 1));
                    st->queues = st->mgr->get_queues();
                    SendMessageW(st->lb_queues, LB_RESETCONTENT, 0, 0);
                    int sel = 0;
                    for (size_t i = 0; i < st->queues.size(); ++i) {
                        SendMessageW(st->lb_queues, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(st->queues[i].name).c_str()));
                        if (st->queues[i].id == new_id) sel = static_cast<int>(i);
                    }
                    st->sel_q = sel;
                    SendMessageW(st->lb_queues, LB_SETCURSEL, sel, 0);
                    load_selected_queue_ui(st);
                    return 0;
                }
                case 903:
                    if (st->sel_q >= 0 && static_cast<size_t>(st->sel_q) < st->queues.size()) {
                        if (st->mgr->delete_queue(st->queues[static_cast<size_t>(st->sel_q)].id)) {
                            st->queues = st->mgr->get_queues();
                            SendMessageW(st->lb_queues, LB_RESETCONTENT, 0, 0);
                            for (const auto& q : st->queues) {
                                SendMessageW(st->lb_queues, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(q.name).c_str()));
                            }
                            st->sel_q = 0;
                            SendMessageW(st->lb_queues, LB_SETCURSEL, 0, 0);
                            load_selected_queue_ui(st);
                        }
                    }
                    return 0;
                case 921:
                case 922: {
                    int row = ListView_GetNextItem(st->lv_items, -1, LVNI_SELECTED);
                    if (row >= 0 && st->sel_q >= 0 && static_cast<size_t>(st->sel_q) < st->queues.size()) {
                        LVITEMW lvi{}; lvi.mask = LVIF_PARAM; lvi.iItem = row;
                        ListView_GetItem(st->lv_items, &lvi);
                        uint64_t id = static_cast<uint64_t>(lvi.lParam);
                        uint32_t qid = st->queues[static_cast<size_t>(st->sel_q)].id;
                        if (st->mgr->move_queue_item(qid, id, LOWORD(wp) == 921 ? -1 : 1)) {
                            st->queues = st->mgr->get_queues();
                            load_selected_queue_ui(st);
                        }
                    }
                    return 0;
                }
                case 923:
                    save_selected_queue_from_ui(st);
                    if (st->sel_q >= 0 && static_cast<size_t>(st->sel_q) < st->queues.size()) {
                        st->mgr->start_queue(st->queues[static_cast<size_t>(st->sel_q)].id);
                    }
                    return 0;
                case 924:
                    if (st->sel_q >= 0 && static_cast<size_t>(st->sel_q) < st->queues.size()) {
                        st->mgr->stop_queue(st->queues[static_cast<size_t>(st->sel_q)].id);
                    }
                    return 0;
                case 925:
                    save_selected_queue_from_ui(st);
                    return 0;
                case IDOK:
                    save_selected_queue_from_ui(st);
                    st->done = true;
                    return 0;
                case IDCANCEL:
                    st->done = true;
                    return 0;
            }
            break;
        case WM_CLOSE:
            if (st) st->done = true;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
} // namespace

void show_scheduler_dialog(HWND owner, DownloadManager& mgr) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = sched_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_SchedDlg";
        RegisterClassExW(&wc);
        reg = true;
    }

    SchedDlgState st;
    st.mgr = &mgr;
    st.queues = mgr.get_queues();
    st.all_items = mgr.get_all_downloads();

    HWND dlg = create_dialog_window(owner, L"OpenDM_SchedDlg", tr("Scheduler & Queues", "Lập lịch & Hàng đợi"),
                                    544, 348, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, &st);
    run_modal_loop(dlg, owner, st.done);
}

} // namespace opendm::ui
