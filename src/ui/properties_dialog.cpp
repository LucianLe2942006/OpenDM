#include "properties_dialog.h"
#include "resource.h"
#include "theme.h"
#include "ui_helpers.h"
#include "../common/format.h"
#include "../common/hash.h"
#include "../common/i18n.h"
#include "../common/utf8.h"

#include <shellapi.h>
#include <thread>

namespace opendm::ui {

namespace {
struct HashResultPayload {
    std::string md5;
    std::string sha1;
    std::string sha256;
};

struct PropsDlgState {
    DownloadItem item;
    HWND ed_md5 = nullptr;
    HWND ed_sha1 = nullptr;
    HWND ed_sha256 = nullptr;
    HWND ed_expected = nullptr;
    HWND lbl_match = nullptr;
    HWND btn_calc = nullptr;
    bool done = false;
};

static void verify_expected(PropsDlgState* st) {
    std::string exp = ascii_lower(trim_ascii(get_window_text_utf8(st->ed_expected)));
    if (exp.empty()) {
        set_window_text_utf8(st->lbl_match, tr("Verification: Enter expected MD5/SHA-1/SHA-256 above",
                                               "Kiểm tra: Nhập mã MD5/SHA-1/SHA-256 mong đợi ở trên"));
    } else {
        std::string m = ascii_lower(get_window_text_utf8(st->ed_md5));
        std::string s1 = ascii_lower(get_window_text_utf8(st->ed_sha1));
        std::string s2 = ascii_lower(get_window_text_utf8(st->ed_sha256));
        if (exp == m || exp == s1 || exp == s2) {
            set_window_text_utf8(st->lbl_match, tr("Verification: MATCHED!", "Kiểm tra: KHỚP HOÀN TOÀN!"));
        } else if (m.empty() || m.find("...") != std::string::npos) {
            set_window_text_utf8(st->lbl_match, tr("Verification: Click Calculate Checksums first",
                                                   "Kiểm tra: Nhấn Tính Checksum trước"));
        } else {
            set_window_text_utf8(st->lbl_match, tr("Verification: MISMATCH!", "Kiểm tra: KHÔNG KHỚP!"));
        }
    }
    InvalidateRect(st->lbl_match, nullptr, TRUE);
}

LRESULT CALLBACK props_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<PropsDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<PropsDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

            int s = scale_dpi(hwnd, 100);
            auto sc = [&](int v) { return MulDiv(v, s, 100); };

            std::wstring full = join_path_w(utf8_to_wide(st->item.save_dir), utf8_to_wide(st->item.filename));
            std::string direct_url = !st->item.final_url.empty() ? st->item.final_url : st->item.url;
            std::string page_url = (!st->item.referer.empty() && st->item.referer != direct_url)
                ? st->item.referer
                : ((st->item.is_media_page && st->item.url != direct_url) ? st->item.url : "");
            bool show_page = st->item.is_media_page && !page_url.empty() && page_url != direct_url;
            int y_off = show_page ? 28 : 0;

            create_label(hwnd, tr("File Name:", "Tên tệp:"), sc(12), sc(14), sc(80), sc(18));
            create_edit(hwnd, st->item.filename, sc(96), sc(11), sc(390), sc(22), 601, ES_READONLY);

            create_label(hwnd, "URL:", sc(12), sc(42), sc(80), sc(18));
            create_edit(hwnd, direct_url, sc(96), sc(39), sc(390), sc(22), 602, ES_READONLY);

            if (show_page) {
                create_label(hwnd, tr("Page:", "Trang nguồn:"), sc(12), sc(70), sc(80), sc(18));
                create_edit(hwnd, page_url, sc(96), sc(67), sc(390), sc(22), 610, ES_READONLY);
            }

            create_label(hwnd, tr("Saved To:", "Đã lưu tại:"), sc(12), sc(70 + y_off), sc(80), sc(18));
            create_edit(hwnd, wide_to_utf8(full), sc(96), sc(67 + y_off), sc(390), sc(22), 603, ES_READONLY);

            create_label(hwnd, tr("Category:", "Phân loại:"), sc(12), sc(98 + y_off), sc(80), sc(18));
            create_label(hwnd,
                         category_to_localized_label(st->item.category) +
                             tr("   |   Size: ", "   |   Dung lượng: ") + format_bytes(st->item.total_size) +
                             tr("   |   Status: ", "   |   Trạng thái: ") + status_to_localized_string(st->item.status),
                         sc(96), sc(98 + y_off), sc(390), sc(18));

            create_groupbox(hwnd, tr("File Integrity Checksums", "Mã kiểm tra toàn vẹn tệp"), sc(12), sc(124 + y_off), sc(474), sc(168));
            create_label(hwnd, "MD5:", sc(24), sc(148 + y_off), sc(60), sc(18));
            st->ed_md5 = create_edit(hwnd, "", sc(96), sc(145 + y_off), sc(378), sc(21), 604, ES_READONLY);
            create_label(hwnd, "SHA-1:", sc(24), sc(174 + y_off), sc(60), sc(18));
            st->ed_sha1 = create_edit(hwnd, "", sc(96), sc(171 + y_off), sc(378), sc(21), 605, ES_READONLY);
            create_label(hwnd, "SHA-256:", sc(24), sc(200 + y_off), sc(60), sc(18));
            st->ed_sha256 = create_edit(hwnd, "", sc(96), sc(197 + y_off), sc(378), sc(21), 606, ES_READONLY);

            create_label(hwnd, tr("Expected:", "Mã mong đợi:"), sc(24), sc(228 + y_off), sc(68), sc(18));
            st->ed_expected = create_edit(hwnd, "", sc(96), sc(225 + y_off), sc(378), sc(21), 607);
            st->lbl_match = create_label(hwnd, tr("Verification: Enter expected MD5/SHA-1/SHA-256 above",
                                                  "Kiểm tra: Nhập mã MD5/SHA-1/SHA-256 mong đợi ở trên"),
                                         sc(96), sc(252 + y_off), sc(378), sc(18));

            st->btn_calc = create_button(hwnd, tr("Calculate Checksums", "Tính Checksum"), sc(12), sc(304 + y_off), sc(150), sc(26), 608);
            create_button(hwnd, tr("Open Folder", "Mở thư mục"), sc(292), sc(304 + y_off), sc(96), sc(26), 609);
            create_button(hwnd, tr("Close", "Đóng"), sc(396), sc(304 + y_off), sc(90), sc(26), IDOK, true);
            apply_window_theme(hwnd, true);
            apply_dialog_controls_theme(hwnd);
            return 0;
        }
        case WM_ERASEBKGND:
            if (handle_themed_erase_bkgnd(hwnd, reinterpret_cast<HDC>(wp), false)) return 1;
            break;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT: {
            COLORREF override_col = CLR_INVALID;
            if (st && msg == WM_CTLCOLORSTATIC && reinterpret_cast<HWND>(lp) == st->lbl_match) {
                const auto& th = active_theme();
                std::string txt = get_window_text_utf8(st->lbl_match);
                if (txt.find("MATCHED!") != std::string::npos || txt.find("KHỚP HOÀN TOÀN!") != std::string::npos) {
                    override_col = th.status_complete;
                } else if (txt.find("MISMATCH!") != std::string::npos || txt.find("KHÔNG KHỚP!") != std::string::npos) {
                    override_col = th.status_error;
                } else {
                    override_col = th.text_muted;
                }
            }
            return handle_themed_ctlcolor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp), nullptr, override_col);
        }
        case WM_APP_HASH_DONE: {
            auto* res = reinterpret_cast<HashResultPayload*>(lp);
            if (res) {
                if (st) {
                    set_window_text_utf8(st->ed_md5, res->md5);
                    set_window_text_utf8(st->ed_sha1, res->sha1);
                    set_window_text_utf8(st->ed_sha256, res->sha256);
                    EnableWindow(st->btn_calc, TRUE);
                    verify_expected(st);
                }
                delete res;
            }
            return 0;
        }
        case WM_COMMAND:
            if (!st) break;
            if (LOWORD(wp) == 607 && HIWORD(wp) == EN_CHANGE) {
                verify_expected(st);
                return 0;
            }
            if (LOWORD(wp) == 608) {
                std::wstring full = join_path_w(utf8_to_wide(st->item.save_dir), utf8_to_wide(st->item.filename));
                EnableWindow(st->btn_calc, FALSE);
                set_window_text_utf8(st->ed_md5, tr("Computing...", "Đang tính..."));
                set_window_text_utf8(st->ed_sha1, tr("Computing...", "Đang tính..."));
                set_window_text_utf8(st->ed_sha256, tr("Computing...", "Đang tính..."));
                std::thread([hwnd, full]() {
                    auto* p = new HashResultPayload();
                    std::string err;
                    p->md5 = compute_file_hash(full, HashAlgo::MD5, &err);
                    p->sha1 = compute_file_hash(full, HashAlgo::SHA1, &err);
                    p->sha256 = compute_file_hash(full, HashAlgo::SHA256, &err);
                    if (p->md5.empty()) p->md5 = err.empty() ? tr("File unavailable", "Không tìm thấy tệp") : err;
                    if (!PostMessageW(hwnd, WM_APP_HASH_DONE, 0, reinterpret_cast<LPARAM>(p))) {
                        delete p;
                    }
                }).detach();
                return 0;
            }
            if (LOWORD(wp) == 609) {
                std::wstring full = join_path_w(utf8_to_wide(st->item.save_dir), utf8_to_wide(st->item.filename));
                std::wstring arg = L"/select,\"" + full + L"\"";
                ShellExecuteW(hwnd, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
                return 0;
            }
            if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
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

void show_properties_dialog(HWND owner, const DownloadItem& item) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = props_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_PropsDlg";
        RegisterClassExW(&wc);
        reg = true;
    }

    PropsDlgState st;
    st.item = item;
    std::string direct_url = !item.final_url.empty() ? item.final_url : item.url;
    std::string page_url = (!item.referer.empty() && item.referer != direct_url)
        ? item.referer
        : ((item.is_media_page && item.url != direct_url) ? item.url : "");
    bool show_page = item.is_media_page && !page_url.empty() && page_url != direct_url;
    HWND dlg = create_dialog_window(owner, L"OpenDM_PropsDlg", tr("Download Properties", "Thuộc tính tải xuống"),
                                    500, show_page ? 370 : 342, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, &st);
    run_modal_loop(dlg, owner, st.done);
}

// ---------------- Download Complete Dialog ----------------
namespace {
struct CompDlgState {
    DownloadItem item;
    bool done = false;
};

LRESULT CALLBACK comp_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<CompDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<CompDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

            int s = scale_dpi(hwnd, 100);
            auto sc = [&](int v) { return MulDiv(v, s, 100); };
            std::wstring full = join_path_w(utf8_to_wide(st->item.save_dir), utf8_to_wide(st->item.filename));

            create_label(hwnd, std::string(tr("Download complete! (", "Tải xuống hoàn tất! (")) + format_bytes(st->item.total_size) + ")",
                         sc(14), sc(12), sc(410), sc(20));
            create_edit(hwnd, st->item.url, sc(14), sc(36), sc(410), sc(22), 701, ES_READONLY);
            create_edit(hwnd, wide_to_utf8(full), sc(14), sc(64), sc(410), sc(22), 702, ES_READONLY);

            create_button(hwnd, tr("Open", "Mở"), sc(122), sc(100), sc(92), sc(26), 703);
            create_button(hwnd, tr("Open Folder", "Mở thư mục"), sc(222), sc(100), sc(102), sc(26), 704);
            create_button(hwnd, tr("Close", "Đóng"), sc(332), sc(100), sc(92), sc(26), IDOK, true);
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
            return handle_themed_ctlcolor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        case WM_COMMAND:
            if (!st) break;
            if (LOWORD(wp) == 703) {
                std::wstring full = join_path_w(utf8_to_wide(st->item.save_dir), utf8_to_wide(st->item.filename));
                ShellExecuteW(hwnd, L"open", full.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                st->done = true;
                return 0;
            }
            if (LOWORD(wp) == 704) {
                std::wstring full = join_path_w(utf8_to_wide(st->item.save_dir), utf8_to_wide(st->item.filename));
                std::wstring arg = L"/select,\"" + full + L"\"";
                ShellExecuteW(hwnd, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
                st->done = true;
                return 0;
            }
            if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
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

void show_download_complete_dialog(HWND owner, const DownloadItem& item) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = comp_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_CompDlg";
        RegisterClassExW(&wc);
        reg = true;
    }

    CompDlgState st;
    st.item = item;
    HWND dlg = create_dialog_window(owner, L"OpenDM_CompDlg", tr("Download Complete", "Tải xuống hoàn tất"),
                                    438, 138, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, &st);
    run_modal_loop(dlg, owner, st.done);
}

} // namespace opendm::ui
