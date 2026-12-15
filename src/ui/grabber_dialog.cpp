#include "grabber_dialog.h"
#include "resource.h"
#include "theme.h"
#include "ui_helpers.h"
#include "../common/i18n.h"
#include "../common/utf8.h"
#include "../engine/site_grabber.h"

#include <commctrl.h>
#include <atomic>
#include <thread>
#include <vector>

namespace opendm::ui {

namespace {
struct GrabberDlgState {
    DownloadManager* mgr = nullptr;
    HWND ed_url = nullptr;
    HWND cb_depth = nullptr;
    HWND cb_filter = nullptr;
    HWND chk_same_dom = nullptr;
    HWND btn_crawl = nullptr;
    HWND lbl_status = nullptr;
    HWND lv_results = nullptr;
    HWND btn_send = nullptr;

    std::atomic<bool> cancel_flag{false};
    std::atomic<bool> crawling{false};
    std::vector<GrabbedResource> results;
    bool done = false;
};

LRESULT CALLBACK grabber_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<GrabberDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<GrabberDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

            int s = scale_dpi(hwnd, 100);
            auto sc = [&](int v) { return MulDiv(v, s, 100); };

            create_label(hwnd, tr("Start URL:", "URL bắt đầu:"), sc(12), sc(14), sc(76), sc(18));
            st->ed_url = create_edit(hwnd, "", sc(92), sc(11), sc(384), sc(22), 1001);
            set_edit_cue_banner(st->ed_url, "https://example.com/gallery/");
            st->btn_crawl = create_button(hwnd, tr("Explore", "Quét trang"), sc(484), sc(11), sc(84), sc(24), 1002, true);

            create_label(hwnd, tr("Depth:", "Độ sâu:"), sc(12), sc(44), sc(52), sc(18));
            st->cb_depth = create_combo(hwnd, sc(68), sc(41), sc(56), sc(100), 1003, true);
            SendMessageW(st->cb_depth, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"1"));
            SendMessageW(st->cb_depth, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"2"));
            SendMessageW(st->cb_depth, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"3"));
            SendMessageW(st->cb_depth, CB_SETCURSEL, 0, 0);

            create_label(hwnd, tr("Filter:", "Bộ lọc:"), sc(136), sc(44), sc(44), sc(18));
            st->cb_filter = create_combo(hwnd, sc(184), sc(41), sc(140), sc(140), 1004, true);
            const char* f_en[] = {"All resources", "Images", "Audio", "Video", "Documents", "Archives"};
            const char* f_vi[] = {"Tất cả tài nguyên", "Hình ảnh", "Âm thanh", "Video", "Tài liệu", "Tệp nén"};
            for (int fi = 0; fi < 6; ++fi) {
                SendMessageW(st->cb_filter, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr(f_en[fi], f_vi[fi])).c_str()));
            }
            SendMessageW(st->cb_filter, CB_SETCURSEL, 0, 0);

            st->chk_same_dom = create_checkbox(hwnd, tr("Stay within same domain", "Chỉ trong cùng tên miền"), sc(338), sc(43), sc(220), sc(20), 1005, true);

            st->lv_results = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                             WS_CHILD | WS_VISIBLE | LVS_REPORT,
                                             sc(12), sc(74), sc(556), sc(230), hwnd,
                                             reinterpret_cast<HMENU>(1006), GetModuleHandleW(nullptr), nullptr);
            ListView_SetExtendedListViewStyle(st->lv_results,
                                              LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_CHECKBOXES);
            SendMessageW(st->lv_results, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_font(hwnd)), TRUE);
            auto add_col = [&](int idx, const char* en, const char* vi, int wpx) {
                std::wstring wt = utf8_to_wide(tr(en, vi));
                LVCOLUMNW c{}; c.mask = LVCF_TEXT | LVCF_WIDTH; c.pszText = const_cast<LPWSTR>(wt.c_str()); c.cx = sc(wpx);
                ListView_InsertColumn(st->lv_results, idx, &c);
            };
            add_col(0, "File Name", "Tên tệp", 180);
            add_col(1, "Category", "Phân loại", 88);
            add_col(2, "URL", "URL", 282);

            st->lbl_status = create_label(hwnd, tr("Ready.", "Sẵn sàng."), sc(12), sc(312), sc(556), sc(18));

            create_button(hwnd, tr("Select All", "Chọn tất cả"), sc(12), sc(338), sc(90), sc(26), 1007);
            create_button(hwnd, tr("Unselect All", "Bỏ chọn hết"), sc(108), sc(338), sc(96), sc(26), 1008);
            st->btn_send = create_button(hwnd, tr("Download Checked", "Tải mục đã chọn"), sc(340), sc(338), sc(138), sc(26), 1009);
            create_button(hwnd, tr("Close", "Đóng"), sc(486), sc(338), sc(82), sc(26), IDCANCEL);

            apply_window_theme(hwnd, true);
            apply_dialog_controls_theme(hwnd);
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
        case WM_APP_GRABBER_PROGRESS: {
            auto* msg_str = reinterpret_cast<std::string*>(lp);
            if (msg_str) {
                if (st) set_window_text_utf8(st->lbl_status, *msg_str);
                delete msg_str;
            }
            return 0;
        }
        case WM_APP_GRABBER_DONE: {
            auto* res_vec = reinterpret_cast<std::vector<GrabbedResource>*>(lp);
            if (res_vec) {
                if (st) {
                    st->results = std::move(*res_vec);
                    ListView_DeleteAllItems(st->lv_results);
                    for (int i = 0; i < static_cast<int>(st->results.size()); ++i) {
                        const auto& r = st->results[static_cast<size_t>(i)];
                        LVITEMW lvi{};
                        lvi.mask = LVIF_TEXT;
                        lvi.iItem = i;
                        std::wstring fn = utf8_to_wide(r.filename);
                        lvi.pszText = const_cast<LPWSTR>(fn.c_str());
                        ListView_InsertItem(st->lv_results, &lvi);
                        std::wstring cat = utf8_to_wide(r.category);
                        std::wstring u = utf8_to_wide(r.url);
                        ListView_SetItemText(st->lv_results, i, 1, const_cast<LPWSTR>(cat.c_str()));
                        ListView_SetItemText(st->lv_results, i, 2, const_cast<LPWSTR>(u.c_str()));
                        ListView_SetCheckState(st->lv_results, i, TRUE);
                    }
                    st->crawling.store(false);
                    set_window_text_utf8(st->btn_crawl, tr("Explore", "Quét trang"));
                }
                delete res_vec;
            }
            return 0;
        }
        case WM_COMMAND:
            if (!st) break;
            switch (LOWORD(wp)) {
                case 1002: {
                    if (st->crawling.load()) {
                        st->cancel_flag.store(true);
                        set_window_text_utf8(st->btn_crawl, tr("Stopping...", "Đang dừng..."));
                        return 0;
                    }
                    std::string start_url = trim_ascii(get_window_text_utf8(st->ed_url));
                    if (!is_http_url(start_url)) {
                        MessageBoxW(hwnd,
                                    utf8_to_wide(tr("Please enter a valid http:// or https:// URL.",
                                                    "Vui lòng nhập URL http:// hoặc https:// hợp lệ.")).c_str(),
                                    utf8_to_wide(tr("OpenDM Site Grabber", "OpenDM Trích xuất trang web")).c_str(), MB_ICONWARNING);
                        return 0;
                    }
                    GrabberOptions opts;
                    opts.start_url = start_url;
                    opts.max_depth = static_cast<int>(SendMessageW(st->cb_depth, CB_GETCURSEL, 0, 0)) + 1;
                    opts.filter = static_cast<GrabberFilter>(std::max<int>(0, static_cast<int>(SendMessageW(st->cb_filter, CB_GETCURSEL, 0, 0))));
                    opts.same_domain_only = (SendMessageW(st->chk_same_dom, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    AppSettings settings = st->mgr->get_settings();
                    opts.http_opts.user_agent = settings.user_agent;
                    opts.http_opts.proxy_mode = settings.proxy_mode;
                    opts.http_opts.proxy_host = settings.proxy_host;
                    opts.http_opts.proxy_port = settings.proxy_port;

                    st->cancel_flag.store(false);
                    st->crawling.store(true);
                    set_window_text_utf8(st->btn_crawl, "Stop");
                    ListView_DeleteAllItems(st->lv_results);

                    std::thread([hwnd, st, opts, settings]() {
                        auto* found = new std::vector<GrabbedResource>(SiteGrabber::crawl(
                            opts, settings, st->cancel_flag, [hwnd](const std::string& m) {
                                auto* p = new std::string(m);
                                if (!PostMessageW(hwnd, WM_APP_GRABBER_PROGRESS, 0, reinterpret_cast<LPARAM>(p))) delete p;
                            }));
                        if (!PostMessageW(hwnd, WM_APP_GRABBER_DONE, 0, reinterpret_cast<LPARAM>(found))) {
                            delete found;
                        }
                    }).detach();
                    return 0;
                }
                case 1007:
                case 1008: {
                    BOOL chk = (LOWORD(wp) == 1007);
                    int cnt = ListView_GetItemCount(st->lv_results);
                    for (int i = 0; i < cnt; ++i) ListView_SetCheckState(st->lv_results, i, chk);
                    return 0;
                }
                case 1009: {
                    int cnt = ListView_GetItemCount(st->lv_results);
                    int added = 0;
                    for (int i = 0; i < cnt && static_cast<size_t>(i) < st->results.size(); ++i) {
                        if (ListView_GetCheckState(st->lv_results, i)) {
                            AddDownloadRequest req;
                            req.url = st->results[static_cast<size_t>(i)].url;
                            req.referer = st->results[static_cast<size_t>(i)].source_page;
                            req.start_immediately = false; // queue in Main Queue
                            req.queue_id = 1;
                            st->mgr->add_download(req);
                            ++added;
                        }
                    }
                    if (added > 0) {
                        st->mgr->start_queue(1);
                    }
                    std::wstring msg_w = utf8_to_wide(
                        std::string(tr("Added ", "Đã thêm ")) + std::to_string(added) +
                        tr(" file(s) to Main Download Queue.", " tệp vào Hàng đợi tải chính."));
                    MessageBoxW(hwnd, msg_w.c_str(),
                                utf8_to_wide(tr("OpenDM Site Grabber", "OpenDM Trích xuất trang web")).c_str(), MB_ICONINFORMATION);
                    return 0;
                }
                case IDCANCEL:
                    st->cancel_flag.store(true);
                    st->done = true;
                    return 0;
            }
            break;
        case WM_CLOSE:
            if (st) {
                st->cancel_flag.store(true);
                st->done = true;
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
} // namespace

void show_site_grabber_dialog(HWND owner, DownloadManager& mgr) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = grabber_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_GrabberDlg";
        RegisterClassExW(&wc);
        reg = true;
    }

    GrabberDlgState st;
    st.mgr = &mgr;
    HWND dlg = create_dialog_window(owner, L"OpenDM_GrabberDlg", tr("OpenDM Site Grabber", "OpenDM Trích xuất trang web"),
                                    580, 376, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, &st);
    run_modal_loop(dlg, owner, st.done);
}

} // namespace opendm::ui
