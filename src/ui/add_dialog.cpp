#include "add_dialog.h"
#include "icons.h"
#include "resource.h"
#include "theme.h"
#include "ui_helpers.h"
#include "../common/format.h"
#include "../common/i18n.h"
#include "../common/utf8.h"
#include "../engine/http_client.h"
#include "../engine/media_downloader.h"

#include <atomic>
#include <thread>

namespace opendm::ui {

// ---------------- Simple URL Input Dialog ----------------
namespace {
struct UrlPromptState {
    HWND hwnd = nullptr;
    HWND ed_url = nullptr;
    std::string url;
    bool ok = false;
    bool done = false;
};

LRESULT CALLBACK url_prompt_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<UrlPromptState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<UrlPromptState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;

            int s = scale_dpi(hwnd, 100);
            auto sc = [&](int v) { return MulDiv(v, s, 100); };
            create_label(hwnd, tr("Address:", "Địa chỉ:"), sc(12), sc(15), sc(60), sc(18));
            st->ed_url = create_edit(hwnd, st->url, sc(76), sc(12), sc(380), sc(23), 101);
            set_edit_cue_banner(st->ed_url, "https://example.com/file.zip");
            create_button(hwnd, tr("OK", "Đồng ý"), sc(292), sc(48), sc(78), sc(26), IDOK, true);
            create_button(hwnd, tr("Cancel", "Hủy"), sc(378), sc(48), sc(78), sc(26), IDCANCEL, false);
            apply_window_theme(hwnd, true);
            apply_dialog_controls_theme(hwnd);
            SetFocus(st->ed_url);
            SendMessageW(st->ed_url, EM_SETSEL, 0, -1);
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
            if (LOWORD(wp) == IDOK) {
                st->url = trim_ascii(get_window_text_utf8(st->ed_url));
                if (!is_http_url(st->url)) {
                    MessageBoxW(hwnd,
                                utf8_to_wide(tr("Please enter a valid http:// or https:// URL.",
                                                "Vui lòng nhập liên kết http:// hoặc https:// hợp lệ.")).c_str(),
                                L"OpenDM", MB_ICONWARNING);
                    return 0;
                }
                st->ok = true;
                st->done = true;
                return 0;
            }
            if (LOWORD(wp) == IDCANCEL) {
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

bool show_add_url_prompt(HWND owner, std::string& out_url) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = url_prompt_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_UrlPrompt";
        RegisterClassExW(&wc);
        reg = true;
    }

    UrlPromptState st;
    st.url = out_url;
    HWND dlg = create_dialog_window(owner, L"OpenDM_UrlPrompt",
                                    tr("Enter new address to download", "Nhập địa chỉ tải xuống mới"),
                                    470, 86, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, &st);
    run_modal_loop(dlg, owner, st.done);
    if (st.ok) out_url = st.url;
    return st.ok;
}

// ---------------- Download File Info Dialog ----------------
namespace {
struct InfoDlgState {
    HWND hwnd = nullptr;
    HWND ed_url = nullptr;
    HWND cb_cat = nullptr;
    HWND cb_format = nullptr;
    HWND cb_quality = nullptr;
    HWND ed_save_path = nullptr;
    HWND ed_desc = nullptr;
    HWND lbl_size = nullptr;
    HWND pic_icon = nullptr;
    HWND lbl_preview_size = nullptr;
    HBITMAP hbmp_icon = nullptr;
    int cur_icon_idx = -1;
    AddDownloadRequest req;
    AppSettings settings;
    bool is_media = false;
    bool setting_path_prog = false;
    bool start_now = true;
    bool accepted = false;
    bool done = false;
    bool user_edited_path = false;
    std::atomic<bool> cancel_probe{false};
    ProbeResult* probe_ptr = nullptr;
};

static void update_save_path_for_cat(InfoDlgState* st, const std::string& filename_only) {
    int idx = static_cast<int>(SendMessageW(st->cb_cat, CB_GETCURSEL, 0, 0));
    std::string cat = "General";
    if (idx > 0 && static_cast<size_t>(idx - 1) < st->settings.categories.size()) {
        cat = st->settings.categories[static_cast<size_t>(idx - 1)].name;
    }
    std::string dir = get_default_dir_for_category(cat, st->settings);
    if (dir.empty()) dir = st->settings.default_save_dir;
    std::string uniq = ensure_unique_filepath(dir, filename_only);
    std::wstring full = join_path_w(utf8_to_wide(dir), utf8_to_wide(uniq));
    st->setting_path_prog = true;
    set_window_text_utf8(st->ed_save_path, wide_to_utf8(full));
    st->setting_path_prog = false;
}

static void update_info_preview_icon(InfoDlgState* st) {
    if (!st || !st->hwnd || !st->pic_icon) return;
    int idx = static_cast<int>(SendMessageW(st->cb_cat, CB_GETCURSEL, 0, 0));
    std::string cat = "General";
    if (idx > 0 && static_cast<size_t>(idx - 1) < st->settings.categories.size()) {
        cat = st->settings.categories[static_cast<size_t>(idx - 1)].name;
    }
    std::string full = trim_ascii(get_window_text_utf8(st->ed_save_path));
    size_t sl = full.find_last_of("\\/");
    std::string fname = (sl == std::string::npos) ? full : full.substr(sl + 1);

    int fidx = file_icon_for_category_or_name(cat, fname);
    if (fidx != st->cur_icon_idx || !st->hbmp_icon) {
        HBITMAP next_bmp = create_file_icon_bitmap(fidx, scale_dpi(st->hwnd, 48));
        if (next_bmp) {
            SendMessageW(st->pic_icon, STM_SETIMAGE, IMAGE_BITMAP, reinterpret_cast<LPARAM>(next_bmp));
            if (st->hbmp_icon) DeleteObject(st->hbmp_icon);
            st->hbmp_icon = next_bmp;
            st->cur_icon_idx = fidx;
        }
    }
    if (st->is_media && st->lbl_preview_size && st->cb_format) {
        int fmt_idx = static_cast<int>(SendMessageW(st->cb_format, CB_GETCURSEL, 0, 0));
        const char* tag = (fmt_idx == 1) ? "M4A Audio" : (fmt_idx == 2 ? "MP3 Audio" : "MP4 Video");
        set_window_text_utf8(st->lbl_preview_size, tag);
    }
}

static void sync_media_format_from_combos(InfoDlgState* st) {
    if (!st || !st->is_media || !st->cb_format || !st->cb_quality) return;
    int fmt_idx = static_cast<int>(SendMessageW(st->cb_format, CB_GETCURSEL, 0, 0));
    int q_idx = static_cast<int>(SendMessageW(st->cb_quality, CB_GETCURSEL, 0, 0));
    EnableWindow(st->cb_quality, fmt_idx == 0 ? TRUE : FALSE);

    if (fmt_idx == 1) {
        st->req.media_format = "audio_m4a";
    } else if (fmt_idx == 2) {
        st->req.media_format = "audio_mp3";
    } else {
        static const char* kQualities[5] = {"best", "1080p", "720p", "480p", "360p"};
        if (q_idx < 0 || q_idx > 4) q_idx = 0;
        st->req.media_format = kQualities[q_idx];
    }
}

static void update_media_extension_and_category(InfoDlgState* st) {
    if (!st || !st->is_media) return;
    int fmt_idx = static_cast<int>(SendMessageW(st->cb_format, CB_GETCURSEL, 0, 0));
    const std::string ext = (fmt_idx == 1) ? ".m4a" : (fmt_idx == 2 ? ".mp3" : ".mp4");
    const std::string target_cat = (fmt_idx == 1 || fmt_idx == 2) ? "Music" : "Video";

    std::string full = trim_ascii(get_window_text_utf8(st->ed_save_path));
    size_t sl = full.find_last_of("\\/");
    std::string dir_part = (sl == std::string::npos) ? "" : full.substr(0, sl);
    std::string fname = (sl == std::string::npos) ? full : full.substr(sl + 1);
    if (fname.empty()) fname = "media";

    size_t dot = fname.rfind('.');
    if (dot != std::string::npos) {
        fname = fname.substr(0, dot) + ext;
    } else {
        fname += ext;
    }

    if (!st->user_edited_path) {
        for (size_t i = 0; i < st->settings.categories.size(); ++i) {
            if (ascii_lower(st->settings.categories[i].name) == ascii_lower(target_cat)) {
                SendMessageW(st->cb_cat, CB_SETCURSEL, static_cast<WPARAM>(i + 1), 0);
                break;
            }
        }
        update_save_path_for_cat(st, fname);
    } else {
        std::wstring next_full = dir_part.empty()
            ? utf8_to_wide(fname)
            : join_path_w(utf8_to_wide(dir_part), utf8_to_wide(fname));
        st->setting_path_prog = true;
        set_window_text_utf8(st->ed_save_path, wide_to_utf8(next_full));
        st->setting_path_prog = false;
    }
}

LRESULT CALLBACK info_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<InfoDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<InfoDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;

            int s = scale_dpi(hwnd, 100);
            auto sc = [&](int v) { return MulDiv(v, s, 100); };

            create_label(hwnd, "URL:", sc(12), sc(14), sc(70), sc(18));
            st->ed_url = create_edit(hwnd, st->req.url, sc(90), sc(11), sc(405), sc(22), 201, ES_READONLY);

            create_label(hwnd, tr("Category:", "Phân loại:"), sc(12), sc(44), sc(70), sc(18));
            st->cb_cat = create_combo(hwnd, sc(90), sc(41), sc(180), sc(160), 202, true);

            bool is_media = st->req.is_media_page || is_media_page_url(st->req.url);
            st->req.is_media_page = is_media;
            st->is_media = is_media;
            std::string mf_lo = ascii_lower(trim_ascii(st->req.media_format));
            bool is_audio_fmt = (mf_lo == "audio_mp3" || mf_lo == "audio_m4a");

            std::string initial_fname = !st->req.filename.empty()
                                            ? sanitize_filename(st->req.filename)
                                            : extract_filename_from_url(st->req.url);
            if (is_media) {
                std::string lo = ascii_lower(initial_fname);
                if (lo == "watch" || lo == "video" || lo == "download" || get_file_extension_upper(initial_fname).empty()) {
                    initial_fname += (mf_lo == "audio_mp3") ? ".mp3"
                                   : (is_audio_fmt ? ".m4a" : ".mp4");
                }
            }
            std::string initial_cat = !st->req.category.empty()
                                          ? st->req.category
                                          : (is_media ? (is_audio_fmt ? "Music" : "Video")
                                                      : guess_category_for_filename(initial_fname, st->settings.categories));

            SendMessageW(st->cb_cat, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("General", "Chung")).c_str()));
            int sel_idx = 0;
            for (size_t i = 0; i < st->settings.categories.size(); ++i) {
                std::wstring wn = utf8_to_wide(category_to_localized_label(st->settings.categories[i].name));
                int idx = static_cast<int>(SendMessageW(st->cb_cat, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wn.c_str())));
                if (ascii_lower(st->settings.categories[i].name) == ascii_lower(initial_cat)) {
                    sel_idx = idx;
                }
            }
            SendMessageW(st->cb_cat, CB_SETCURSEL, sel_idx, 0);

            std::string size_init = is_media
                ? tr("Source: Media stream", "Nguồn: Luồng đa phương tiện")
                : tr("File size: Probing...", "Dung lượng: Đang kiểm tra...");
            st->lbl_size = create_label(hwnd, size_init, sc(285), sc(44), sc(210), sc(18));

            int y_off = is_media ? 32 : 0;
            if (is_media) {
                create_label(hwnd, tr("Format:", "Định dạng:"), sc(12), sc(74), sc(70), sc(18));
                st->cb_format = create_combo(hwnd, sc(90), sc(71), sc(142), sc(120), 207, true);
                SendMessageW(st->cb_format, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"MP4 (Video)"));
                SendMessageW(st->cb_format, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("M4A (Audio)", "M4A (Âm thanh)")).c_str()));
                SendMessageW(st->cb_format, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("MP3 (Audio)", "MP3 (Âm thanh)")).c_str()));
                int fmt_sel = (mf_lo == "audio_m4a") ? 1 : (mf_lo == "audio_mp3" ? 2 : 0);
                SendMessageW(st->cb_format, CB_SETCURSEL, fmt_sel, 0);

                create_label(hwnd, tr("Quality:", "Chất lượng:"), sc(244), sc(74), sc(78), sc(18));
                st->cb_quality = create_combo(hwnd, sc(326), sc(71), sc(169), sc(160), 208, true);
                SendMessageW(st->cb_quality, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Best", "Cao nhất")).c_str()));
                SendMessageW(st->cb_quality, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"1080p Full HD"));
                SendMessageW(st->cb_quality, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"720p HD"));
                SendMessageW(st->cb_quality, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"480p"));
                SendMessageW(st->cb_quality, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"360p"));
                int q_sel = 0;
                if (mf_lo == "1080p") q_sel = 1;
                else if (mf_lo == "720p") q_sel = 2;
                else if (mf_lo == "480p") q_sel = 3;
                else if (mf_lo == "360p") q_sel = 4;
                SendMessageW(st->cb_quality, CB_SETCURSEL, q_sel, 0);
                sync_media_format_from_combos(st);
            }

            create_label(hwnd, tr("Save As:", "Lưu thành:"), sc(12), sc(74 + y_off), sc(70), sc(18));
            st->ed_save_path = create_edit(hwnd, "", sc(90), sc(71 + y_off), sc(368), sc(22), 203);
            create_button(hwnd, "...", sc(464), sc(71 + y_off), sc(31), sc(22), 204);
            update_save_path_for_cat(st, initial_fname);

            create_label(hwnd, tr("Description:", "Mô tả:"), sc(12), sc(104 + y_off), sc(72), sc(18));
            st->ed_desc = create_edit(hwnd, st->req.description, sc(90), sc(101 + y_off), sc(405), sc(22), 205);

            // IDM-style right-side file type icon & quick size/format preview
            st->pic_icon = CreateWindowExW(
                0, L"STATIC", nullptr, WS_CHILD | WS_VISIBLE | SS_BITMAP | SS_CENTERIMAGE,
                sc(518), sc(16), sc(48), sc(48), hwnd, nullptr, nullptr, nullptr);
            std::string preview_init = is_media
                ? (mf_lo == "audio_mp3" ? "MP3 Audio" : (mf_lo == "audio_m4a" ? "M4A Audio" : "MP4 Video"))
                : "...";
            st->lbl_preview_size = CreateWindowExW(
                0, L"STATIC", utf8_to_wide(preview_init).c_str(),
                WS_CHILD | WS_VISIBLE | SS_CENTER,
                sc(502), sc(70), sc(80), sc(32), hwnd, nullptr, nullptr, nullptr);

            create_button(hwnd, tr("Download Later", "Tải sau"), sc(285), sc(142 + y_off), sc(104), sc(28), 206, false);
            create_button(hwnd, tr("Start Download", "Bắt đầu tải"), sc(395), sc(142 + y_off), sc(106), sc(28), IDOK, true);
            create_button(hwnd, tr("Cancel", "Hủy"), sc(507), sc(142 + y_off), sc(75), sc(28), IDCANCEL, false);
            apply_window_theme(hwnd, true);
            apply_dialog_controls_theme(hwnd);
            update_info_preview_icon(st);

            if (!is_media) {
                // Launch async probe to detect real Content-Length & Content-Disposition filename
                std::string probe_url = st->req.url;
                HttpRequestOptions opts;
                opts.referer = st->req.referer;
                opts.cookies = st->req.cookies;
                opts.user_agent = st->req.user_agent.empty() ? st->settings.user_agent : st->req.user_agent;
                opts.proxy_mode = st->settings.proxy_mode;
                opts.proxy_host = st->settings.proxy_host;
                opts.proxy_port = st->settings.proxy_port;
                opts.timeout_sec = 8;

                std::thread([hwnd, probe_url, opts]() {
                    auto* pr = new ProbeResult(HttpClient::probe_url(probe_url, opts));
                    if (!PostMessageW(hwnd, WM_APP_PROBE_DONE, 0, reinterpret_cast<LPARAM>(pr))) {
                        delete pr;
                    }
                }).detach();
            }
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
        case WM_APP_PROBE_DONE: {
            auto* pr = reinterpret_cast<ProbeResult*>(lp);
            if (pr) {
                if (st && !st->cancel_probe.load()) {
                    if (pr->ok) {
                        std::string sz_str = pr->total_size > 0
                            ? format_bytes(pr->total_size)
                            : (pr->is_hls ? tr("HLS Stream", "Luồng HLS") : tr("Unknown", "Không rõ"));
                        set_window_text_utf8(st->lbl_size, std::string(tr("File size: ", "Dung lượng: ")) + sz_str);
                        if (st->lbl_preview_size) {
                            set_window_text_utf8(st->lbl_preview_size, sz_str);
                        }
                        if (pr->is_hls) st->req.is_hls = true;
                        if (!st->user_edited_path && !pr->suggested_filename.empty() && st->req.filename.empty()) {
                            std::string fname = pr->suggested_filename;
                            if (pr->is_hls && get_file_extension_upper(fname) == "M3U8") {
                                size_t dot = fname.rfind('.');
                                fname = (dot == std::string::npos ? fname : fname.substr(0, dot)) + ".ts";
                            }
                            std::string cat = guess_category_for_filename(fname, st->settings.categories);
                            for (size_t i = 0; i < st->settings.categories.size(); ++i) {
                                if (ascii_lower(st->settings.categories[i].name) == ascii_lower(cat)) {
                                    SendMessageW(st->cb_cat, CB_SETCURSEL, static_cast<WPARAM>(i + 1), 0);
                                    break;
                                }
                            }
                            update_save_path_for_cat(st, fname);
                        }
                        update_info_preview_icon(st);
                    } else {
                        set_window_text_utf8(st->lbl_size, tr("File size: Unknown", "Dung lượng: Không rõ"));
                        if (st->lbl_preview_size) {
                            set_window_text_utf8(st->lbl_preview_size, tr("Unknown", "Không rõ"));
                        }
                    }
                }
                delete pr;
            }
            return 0;
        }
        case WM_COMMAND:
            if (!st) break;
            if (LOWORD(wp) == 202 && HIWORD(wp) == CBN_SELCHANGE) {
                std::string cur = get_window_text_utf8(st->ed_save_path);
                size_t sl = cur.find_last_of("\\/");
                std::string fn = (sl == std::string::npos) ? cur : cur.substr(sl + 1);
                update_save_path_for_cat(st, fn.empty() ? "download.bin" : fn);
                update_info_preview_icon(st);
                return 0;
            }
            if (LOWORD(wp) == 203 && HIWORD(wp) == EN_CHANGE) {
                if (!st->setting_path_prog) st->user_edited_path = true;
                update_info_preview_icon(st);
                return 0;
            }
            if (LOWORD(wp) == 207 && HIWORD(wp) == CBN_SELCHANGE) {
                sync_media_format_from_combos(st);
                update_media_extension_and_category(st);
                update_info_preview_icon(st);
                return 0;
            }
            if (LOWORD(wp) == 208 && HIWORD(wp) == CBN_SELCHANGE) {
                sync_media_format_from_combos(st);
                return 0;
            }
            if (LOWORD(wp) == 204) {
                std::string cur = get_window_text_utf8(st->ed_save_path);
                size_t sl = cur.find_last_of("\\/");
                std::string fn = (sl == std::string::npos) ? cur : cur.substr(sl + 1);
                std::string picked = save_file_dialog_utf8(hwnd, L"All Files (*.*)\0*.*\0", fn, tr("Save Download As", "Lưu tệp tải thành"));
                if (!picked.empty()) {
                    set_window_text_utf8(st->ed_save_path, picked);
                    st->user_edited_path = true;
                    update_info_preview_icon(st);
                }
                return 0;
            }
            if (LOWORD(wp) == 206 || LOWORD(wp) == IDOK) {
                if (st->is_media) sync_media_format_from_combos(st);
                st->start_now = (LOWORD(wp) == IDOK);
                std::string full = trim_ascii(get_window_text_utf8(st->ed_save_path));
                size_t sl = full.find_last_of("\\/");
                if (sl != std::string::npos) {
                    st->req.save_dir = full.substr(0, sl);
                    st->req.filename = sanitize_filename(full.substr(sl + 1));
                } else {
                    st->req.save_dir = st->settings.default_save_dir;
                    st->req.filename = sanitize_filename(full);
                }
                int idx = static_cast<int>(SendMessageW(st->cb_cat, CB_GETCURSEL, 0, 0));
                if (idx > 0 && static_cast<size_t>(idx - 1) < st->settings.categories.size()) {
                    st->req.category = st->settings.categories[static_cast<size_t>(idx - 1)].name;
                } else {
                    st->req.category = "General";
                }
                st->req.description = get_window_text_utf8(st->ed_desc);
                st->req.start_immediately = st->start_now;
                st->accepted = true;
                st->cancel_probe.store(true);
                st->done = true;
                return 0;
            }
            if (LOWORD(wp) == IDCANCEL) {
                st->cancel_probe.store(true);
                st->done = true;
                return 0;
            }
            break;
        case WM_CLOSE:
            if (st) {
                st->cancel_probe.store(true);
                st->done = true;
            }
            return 0;
        case WM_DESTROY:
            if (st && st->hbmp_icon) {
                DeleteObject(st->hbmp_icon);
                st->hbmp_icon = nullptr;
            }
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
} // namespace

bool show_download_info_dialog(HWND owner, DownloadManager& mgr, const AddDownloadRequest& initial,
                               AddDownloadRequest& out_req, bool& out_start_now) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = info_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_InfoDlg";
        RegisterClassExW(&wc);
        reg = true;
    }

    InfoDlgState st;
    st.req = initial;
    st.settings = mgr.get_settings();
    bool is_media = initial.is_media_page || is_media_page_url(initial.url);
    HWND dlg = create_dialog_window(owner, L"OpenDM_InfoDlg", tr("Download File Info", "Thông tin tệp tải xuống"),
                                    594, is_media ? 214 : 182, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, &st);
    run_modal_loop(dlg, owner, st.done);
    if (st.accepted) {
        out_req = st.req;
        out_start_now = st.start_now;
    }
    return st.accepted;
}

// ---------------- Batch Download Dialog ----------------
namespace {
struct BatchDlgState {
    HWND hwnd = nullptr;
    HWND ed_pattern = nullptr;
    HWND ed_dir = nullptr;
    HWND lb_preview = nullptr;
    HWND chk_later = nullptr;
    std::vector<std::string> urls;
    std::string save_dir;
    bool start_later = false;
    bool ok = false;
    bool done = false;
};

static void refresh_batch_preview(BatchDlgState* st) {
    std::string pat = get_window_text_utf8(st->ed_pattern);
    auto list = expand_batch_url(pat, 500);
    SendMessageW(st->lb_preview, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < list.size() && i < 200; ++i) {
        SendMessageW(st->lb_preview, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(list[i]).c_str()));
    }
}

LRESULT CALLBACK batch_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<BatchDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<BatchDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;

            int s = scale_dpi(hwnd, 100);
            auto sc = [&](int v) { return MulDiv(v, s, 100); };

            create_label(hwnd, tr("Address pattern (e.g. https://host/file_[01-10].zip or [a-z]):",
                                  "Mẫu địa chỉ (vd: https://host/file_[01-10].zip hoặc [a-z]):"),
                         sc(12), sc(10), sc(480), sc(18));
            st->ed_pattern = create_edit(hwnd, "https://example.com/part_[01-05].zip", sc(12), sc(30), sc(480), sc(22), 301);

            create_label(hwnd, tr("Preview (expanded URLs):", "Xem trước (danh sách URL mở rộng):"), sc(12), sc(60), sc(250), sc(18));
            st->lb_preview = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                             WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
                                             sc(12), sc(80), sc(480), sc(130), hwnd,
                                             reinterpret_cast<HMENU>(302), GetModuleHandleW(nullptr), nullptr);
            SendMessageW(st->lb_preview, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_font()), TRUE);

            create_label(hwnd, tr("Save to folder:", "Lưu vào thư mục:"), sc(12), sc(220), sc(106), sc(18));
            st->ed_dir = create_edit(hwnd, st->save_dir, sc(120), sc(217), sc(334), sc(22), 303);
            create_button(hwnd, "...", sc(460), sc(217), sc(32), sc(22), 304);

            st->chk_later = create_checkbox(hwnd, tr("Add to queue without starting (Download Later)",
                                                     "Thêm vào hàng đợi chưa tải ngay (Tải sau)"),
                                            sc(12), sc(248), sc(340), sc(20), 305, false);

            create_button(hwnd, tr("OK", "Đồng ý"), sc(332), sc(276), sc(76), sc(26), IDOK, true);
            create_button(hwnd, tr("Cancel", "Hủy"), sc(416), sc(276), sc(76), sc(26), IDCANCEL, false);
            apply_window_theme(hwnd, true);
            apply_dialog_controls_theme(hwnd);
            refresh_batch_preview(st);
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
            if (LOWORD(wp) == 301 && HIWORD(wp) == EN_CHANGE) {
                refresh_batch_preview(st);
                return 0;
            }
            if (LOWORD(wp) == 304) {
                std::string picked = browse_for_folder_utf8(hwnd, tr("Select Destination Folder", "Chọn thư mục lưu"), get_window_text_utf8(st->ed_dir));
                if (!picked.empty()) set_window_text_utf8(st->ed_dir, picked);
                return 0;
            }
            if (LOWORD(wp) == IDOK) {
                std::string pat = trim_ascii(get_window_text_utf8(st->ed_pattern));
                st->urls = expand_batch_url(pat, 2000);
                if (st->urls.empty() || !is_http_url(st->urls.front())) {
                    MessageBoxW(hwnd,
                                utf8_to_wide(tr("Please enter a valid URL pattern.", "Vui lòng nhập mẫu URL hợp lệ.")).c_str(),
                                L"OpenDM", MB_ICONWARNING);
                    return 0;
                }
                st->save_dir = trim_ascii(get_window_text_utf8(st->ed_dir));
                st->start_later = (SendMessageW(st->chk_later, BM_GETCHECK, 0, 0) == BST_CHECKED);
                st->ok = true;
                st->done = true;
                return 0;
            }
            if (LOWORD(wp) == IDCANCEL) {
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

bool show_batch_download_dialog(HWND owner, const AppSettings& settings,
                                std::vector<std::string>& out_urls, std::string& out_save_dir,
                                bool& out_start_later) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = batch_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_BatchDlg";
        RegisterClassExW(&wc);
        reg = true;
    }

    BatchDlgState st;
    st.save_dir = settings.default_save_dir;
    HWND dlg = create_dialog_window(owner, L"OpenDM_BatchDlg", tr("Add Batch Download", "Tải hàng loạt"),
                                    504, 314, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, &st);
    run_modal_loop(dlg, owner, st.done);
    if (st.ok) {
        out_urls = std::move(st.urls);
        out_save_dir = st.save_dir;
        out_start_later = st.start_later;
    }
    return st.ok;
}

// ---------------- Refresh Address Dialog (Manual + Auto-Capture) ----------------
namespace {
struct RefreshDlgState {
    DownloadItem item;
    HWND ed_url = nullptr;
    std::string out_url;
    RefreshAddressChoice choice = RefreshAddressChoice::Cancel;
    bool done = false;
};

LRESULT CALLBACK refresh_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<RefreshDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<RefreshDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            int s = scale_dpi(hwnd, 100);
            auto sc = [&](int v) { return MulDiv(v, s, 100); };

            create_label(hwnd,
                         std::string(tr("File: ", "Tệp: ")) + st->item.filename,
                         sc(12), sc(12), sc(466), sc(18));
            create_label(hwnd,
                         tr("Paste the new download URL below, or open the source page to auto-capture:",
                            "Dán URL tải mới bên dưới, hoặc mở trang nguồn để tự động bắt link mới:"),
                         sc(12), sc(36), sc(466), sc(18));
            st->ed_url = create_edit(hwnd, st->item.url, sc(12), sc(58), sc(466), sc(22), 701);

            create_button(hwnd, tr("Open Page & Auto-Capture", "Mở trang & Tự bắt link"),
                          sc(12), sc(94), sc(188), sc(28), 702, false);
            create_button(hwnd, tr("Update URL", "Cập nhật URL"),
                          sc(284), sc(94), sc(108), sc(28), IDOK, true);
            create_button(hwnd, tr("Cancel", "Hủy"),
                          sc(400), sc(94), sc(78), sc(28), IDCANCEL, false);
            apply_window_theme(hwnd, true);
            apply_dialog_controls_theme(hwnd);
            SetFocus(st->ed_url);
            SendMessageW(st->ed_url, EM_SETSEL, 0, -1);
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
            if (LOWORD(wp) == 702) {
                st->choice = RefreshAddressChoice::AutoCaptureBrowser;
                st->done = true;
                return 0;
            }
            if (LOWORD(wp) == IDOK) {
                std::string u = trim_ascii(get_window_text_utf8(st->ed_url));
                if (!is_http_url(u)) {
                    MessageBoxW(hwnd,
                                utf8_to_wide(tr("Please enter a valid http:// or https:// URL.",
                                                "Vui lòng nhập URL http:// hoặc https:// hợp lệ.")).c_str(),
                                L"OpenDM", MB_ICONWARNING);
                    return 0;
                }
                st->out_url = u;
                st->choice = RefreshAddressChoice::ManualUrl;
                st->done = true;
                return 0;
            }
            if (LOWORD(wp) == IDCANCEL) {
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

RefreshAddressChoice show_refresh_address_dialog_ex(HWND owner, const DownloadItem& item, std::string& out_new_url) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = refresh_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_RefreshAddrDlg";
        RegisterClassExW(&wc);
        reg = true;
    }
    RefreshDlgState st;
    st.item = item;
    HWND dlg = create_dialog_window(owner, L"OpenDM_RefreshAddrDlg",
                                    tr("Refresh Download Address", "Làm mới địa chỉ tải"),
                                    490, 134, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, &st);
    run_modal_loop(dlg, owner, st.done);
    if (st.choice == RefreshAddressChoice::ManualUrl) {
        out_new_url = st.out_url;
    }
    return st.choice;
}

bool show_refresh_address_dialog(HWND owner, const DownloadItem& item, std::string& out_new_url) {
    return show_refresh_address_dialog_ex(owner, item, out_new_url) == RefreshAddressChoice::ManualUrl;
}

// ---------------- Duplicate Download Dialog ----------------
namespace {
struct DupDlgState {
    DownloadItem existing;
    DuplicateAction action = DuplicateAction::Cancel;
    bool done = false;
};

LRESULT CALLBACK dup_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<DupDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<DupDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            int s = scale_dpi(hwnd, 100);
            auto sc = [&](int v) { return MulDiv(v, s, 100); };

            create_label(hwnd,
                         tr("This URL already exists in your OpenDM download list:",
                            "Liên kết này đã tồn tại trong danh sách tải của OpenDM:"),
                         sc(14), sc(12), sc(456), sc(18));

            std::string info = st->existing.filename + "  [" + status_to_localized_string(st->existing.status) + "]";
            if (st->existing.total_size > 0) {
                info += " — " + format_bytes(st->existing.total_size);
            }
            create_label_ellipsis(hwnd, info, sc(14), sc(36), sc(456), sc(18));
            create_label_ellipsis(hwnd, st->existing.save_dir, sc(14), sc(56), sc(456), sc(18));

            bool is_done = (st->existing.status == DownloadStatus::Completed);
            create_button(hwnd,
                          is_done ? tr("Open Existing File", "Mở tệp đã có")
                                  : tr("Resume Existing", "Tiếp tục mục đã có"),
                          sc(14), sc(90), sc(150), sc(28), 711, true);
            create_button(hwnd, tr("Download New Copy", "Tải bản mới"),
                          sc(170), sc(90), sc(124), sc(28), 712, false);
            create_button(hwnd, tr("Overwrite", "Ghi đè"),
                          sc(300), sc(90), sc(86), sc(28), 713, false);
            create_button(hwnd, tr("Cancel", "Hủy"),
                          sc(392), sc(90), sc(78), sc(28), IDCANCEL, false);

            apply_window_theme(hwnd, true);
            apply_dialog_controls_theme(hwnd);
            return 0;
        }
        case WM_ERASEBKGND:
            if (handle_themed_erase_bkgnd(hwnd, reinterpret_cast<HDC>(wp), false)) return 1;
            break;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            return handle_themed_ctlcolor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        case WM_COMMAND:
            if (!st) break;
            switch (LOWORD(wp)) {
                case 711: st->action = DuplicateAction::ResumeOrOpen; st->done = true; return 0;
                case 712: st->action = DuplicateAction::AutoRename;   st->done = true; return 0;
                case 713: st->action = DuplicateAction::Overwrite;    st->done = true; return 0;
                case IDCANCEL: st->action = DuplicateAction::Cancel;  st->done = true; return 0;
            }
            break;
        case WM_CLOSE:
            if (st) st->done = true;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
} // namespace

DuplicateAction show_duplicate_download_dialog(HWND owner, const DownloadItem& existing) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = dup_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_DuplicateDlg";
        RegisterClassExW(&wc);
        reg = true;
    }
    DupDlgState st;
    st.existing = existing;
    HWND dlg = create_dialog_window(owner, L"OpenDM_DuplicateDlg",
                                    tr("Duplicate Download Link", "Liên kết tải bị trùng"),
                                    484, 130, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, &st);
    run_modal_loop(dlg, owner, st.done);
    return st.action;
}

// ---------------- Interactive Link Picker Dialog ("Download All Links") ----------------
namespace {
struct PickerRow {
    std::string url;
    std::string filename;
    std::string ext;
    bool checked = true;
};

struct LinkPickerState {
    AppSettings settings;
    std::vector<QueueConfig> queues;
    std::vector<PickerRow> rows;
    std::vector<size_t> visible_indices;

    HWND ed_filter = nullptr;
    HWND lv_links = nullptr;
    HWND ed_dir = nullptr;
    HWND cb_queue = nullptr;
    bool populating = false;

    std::vector<std::string> selected_urls;
    std::string save_dir;
    uint32_t queue_id = 1;
    bool start_now = true;
    bool accepted = false;
    bool done = false;
};

static void refresh_picker_list(LinkPickerState* st) {
    if (!st || !st->lv_links) return;
    std::string q = ascii_lower(trim_ascii(get_window_text_utf8(st->ed_filter)));
    st->populating = true;
    SendMessageW(st->lv_links, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(st->lv_links);
    st->visible_indices.clear();

    for (size_t i = 0; i < st->rows.size(); ++i) {
        const auto& r = st->rows[i];
        if (!q.empty()) {
            std::string fn_lo = ascii_lower(r.filename);
            std::string ext_lo = ascii_lower(r.ext);
            std::string url_lo = ascii_lower(r.url);
            if (fn_lo.find(q) == std::string::npos &&
                ext_lo.find(q) == std::string::npos &&
                url_lo.find(q) == std::string::npos) {
                continue;
            }
        }
        int row_idx = static_cast<int>(st->visible_indices.size());
        st->visible_indices.push_back(i);

        std::wstring wfn = utf8_to_wide(r.filename);
        LVITEMW lvi{};
        lvi.mask = LVIF_TEXT | LVIF_PARAM;
        lvi.iItem = row_idx;
        lvi.lParam = static_cast<LPARAM>(i);
        lvi.pszText = const_cast<LPWSTR>(wfn.c_str());
        ListView_InsertItem(st->lv_links, &lvi);

        std::wstring wext = utf8_to_wide(r.ext);
        std::wstring wurl = utf8_to_wide(r.url);
        ListView_SetItemText(st->lv_links, row_idx, 1, const_cast<LPWSTR>(wext.c_str()));
        ListView_SetItemText(st->lv_links, row_idx, 2, const_cast<LPWSTR>(wurl.c_str()));
        ListView_SetCheckState(st->lv_links, row_idx, r.checked ? TRUE : FALSE);
    }
    SendMessageW(st->lv_links, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(st->lv_links, nullptr, TRUE);
    st->populating = false;
}

LRESULT CALLBACK picker_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<LinkPickerState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<LinkPickerState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

            int s = scale_dpi(hwnd, 100);
            auto sc = [&](int v) { return MulDiv(v, s, 100); };

            create_label(hwnd, tr("Filter links (extension or text):", "Lọc liên kết (đuôi tệp hoặc từ khóa):"),
                         sc(12), sc(12), sc(210), sc(18));
            st->ed_filter = create_edit(hwnd, "", sc(226), sc(9), sc(210), sc(22), 751);
            set_edit_cue_banner(st->ed_filter, tr("e.g. zip, mp4, pdf...", "vd: zip, mp4, pdf..."));
            create_button(hwnd, tr("Check All", "Chọn tất cả"), sc(444), sc(8), sc(86), sc(24), 752);
            create_button(hwnd, tr("Uncheck All", "Bỏ chọn"), sc(536), sc(8), sc(86), sc(24), 753);

            st->lv_links = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                           WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SHOWSELALWAYS,
                                           sc(12), sc(40), sc(610), sc(250), hwnd,
                                           reinterpret_cast<HMENU>(754), GetModuleHandleW(nullptr), nullptr);
            ListView_SetExtendedListViewStyle(st->lv_links, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
            SendMessageW(st->lv_links, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_font(hwnd)), TRUE);
            apply_explorer_theme(st->lv_links);

            auto add_col = [&](int idx, const char* en, const char* vi, int w) {
                std::wstring wt = utf8_to_wide(tr(en, vi));
                LVCOLUMNW lvc{};
                lvc.mask = LVCF_TEXT | LVCF_WIDTH;
                lvc.cx = sc(w);
                lvc.pszText = const_cast<LPWSTR>(wt.c_str());
                ListView_InsertColumn(st->lv_links, idx, &lvc);
            };
            add_col(0, "File Name", "Tên tệp", 180);
            add_col(1, "Ext", "Đuôi", 64);
            add_col(2, "URL", "URL", 340);

            create_label(hwnd, tr("Save to:", "Lưu vào:"), sc(12), sc(304), sc(70), sc(18));
            st->ed_dir = create_edit(hwnd, st->save_dir, sc(86), sc(301), sc(496), sc(22), 755);
            create_button(hwnd, "...", sc(588), sc(301), sc(34), sc(22), 756);

            create_label(hwnd, tr("Queue:", "Hàng đợi:"), sc(12), sc(336), sc(70), sc(18));
            st->cb_queue = create_combo(hwnd, sc(86), sc(333), sc(210), sc(140), 757, true);
            for (const auto& q : st->queues) {
                SendMessageW(st->cb_queue, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(q.name).c_str()));
            }
            SendMessageW(st->cb_queue, CB_SETCURSEL, 0, 0);

            create_button(hwnd, tr("Download Later", "Tải sau"), sc(312), sc(368), sc(108), sc(28), 758, false);
            create_button(hwnd, tr("Start Selected", "Tải mục đã chọn"), sc(426), sc(368), sc(114), sc(28), IDOK, true);
            create_button(hwnd, tr("Cancel", "Hủy"), sc(546), sc(368), sc(76), sc(28), IDCANCEL, false);

            apply_window_theme(hwnd, true);
            apply_control_theme(st->lv_links);
            apply_dialog_controls_theme(hwnd);
            refresh_picker_list(st);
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
        case WM_NOTIFY:
            if (st && !st->populating) {
                auto* hdr = reinterpret_cast<NMHDR*>(lp);
                if (hdr && hdr->idFrom == 754 && hdr->code == LVN_ITEMCHANGED) {
                    auto* nmlv = reinterpret_cast<NMLISTVIEW*>(lp);
                    if ((nmlv->uChanged & LVIF_STATE) &&
                        ((nmlv->uNewState ^ nmlv->uOldState) & LVIS_STATEIMAGEMASK)) {
                        size_t row_idx = static_cast<size_t>(nmlv->lParam);
                        if (row_idx < st->rows.size()) {
                            st->rows[row_idx].checked = ListView_GetCheckState(st->lv_links, nmlv->iItem) != FALSE;
                        }
                    }
                }
            }
            return 0;
        case WM_COMMAND:
            if (!st) break;
            if (LOWORD(wp) == 751 && HIWORD(wp) == EN_CHANGE) {
                refresh_picker_list(st);
                return 0;
            }
            if (LOWORD(wp) == 752 || LOWORD(wp) == 753) {
                bool check = (LOWORD(wp) == 752);
                for (size_t idx : st->visible_indices) {
                    st->rows[idx].checked = check;
                }
                refresh_picker_list(st);
                return 0;
            }
            if (LOWORD(wp) == 756) {
                std::string picked = browse_for_folder_utf8(hwnd, tr("Select Save Folder", "Chọn thư mục lưu"),
                                                            get_window_text_utf8(st->ed_dir));
                if (!picked.empty()) set_window_text_utf8(st->ed_dir, picked);
                return 0;
            }
            if (LOWORD(wp) == 758 || LOWORD(wp) == IDOK) {
                st->selected_urls.clear();
                for (const auto& r : st->rows) {
                    if (r.checked) st->selected_urls.push_back(r.url);
                }
                if (st->selected_urls.empty()) {
                    MessageBoxW(hwnd,
                                utf8_to_wide(tr("Please select at least one URL.", "Vui lòng chọn ít nhất một URL.")).c_str(),
                                L"OpenDM", MB_ICONWARNING);
                    return 0;
                }
                st->save_dir = trim_ascii(get_window_text_utf8(st->ed_dir));
                int qsel = static_cast<int>(SendMessageW(st->cb_queue, CB_GETCURSEL, 0, 0));
                st->queue_id = (qsel >= 0 && static_cast<size_t>(qsel) < st->queues.size())
                                   ? st->queues[static_cast<size_t>(qsel)].id
                                   : 1;
                st->start_now = (LOWORD(wp) == IDOK);
                st->accepted = true;
                st->done = true;
                return 0;
            }
            if (LOWORD(wp) == IDCANCEL) {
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

bool show_link_picker_dialog(HWND owner,
                             const AppSettings& settings,
                             const std::vector<QueueConfig>& queues,
                             const std::vector<std::string>& input_urls,
                             std::vector<std::string>& out_selected_urls,
                             std::string& out_save_dir,
                             uint32_t& out_queue_id,
                             bool& out_start_now) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = picker_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_LinkPickerDlg";
        RegisterClassExW(&wc);
        reg = true;
    }
    LinkPickerState st;
    st.settings = settings;
    st.queues = queues;
    st.save_dir = settings.default_save_dir;
    for (const auto& u : input_urls) {
        if (!is_http_url(u)) continue;
        PickerRow r;
        r.url = u;
        r.filename = extract_filename_from_url(u);
        r.ext = get_file_extension_upper(r.filename);
        r.checked = true;
        st.rows.push_back(std::move(r));
    }
    if (st.rows.empty()) return false;

    HWND dlg = create_dialog_window(owner, L"OpenDM_LinkPickerDlg",
                                    tr("Download All Links with OpenDM", "Tải hàng loạt liên kết với OpenDM"),
                                    634, 408, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, &st);
    run_modal_loop(dlg, owner, st.done);
    if (st.accepted) {
        out_selected_urls = std::move(st.selected_urls);
        out_save_dir = st.save_dir;
        out_queue_id = st.queue_id;
        out_start_now = st.start_now;
    }
    return st.accepted;
}

// ---------------- Global Speed Limiter Dialog ----------------
namespace {
struct SpeedDlgState {
    HWND chk = nullptr;
    HWND ed = nullptr;
    bool enabled = false;
    uint64_t kbps = 500;
    bool ok = false;
    bool done = false;
};

LRESULT CALLBACK speed_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<SpeedDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<SpeedDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            int s = scale_dpi(hwnd, 100);
            auto sc = [&](int v) { return MulDiv(v, s, 100); };
            st->chk = create_checkbox(hwnd, tr("Enable global Speed Limiter", "Bật giới hạn tốc độ toàn cục"), sc(12), sc(12), sc(250), sc(20), 401, st->enabled);
            create_label(hwnd, tr("Maximum download speed (KB/s, 0 = unlimited):", "Tốc độ tải tối đa (KB/s, 0 = không giới hạn):"), sc(12), sc(42), sc(270), sc(18));
            st->ed = create_edit(hwnd, std::to_string(st->kbps), sc(12), sc(64), sc(120), sc(22), 402, ES_NUMBER);
            create_button(hwnd, tr("OK", "Đồng ý"), sc(122), sc(102), sc(74), sc(26), IDOK, true);
            create_button(hwnd, tr("Cancel", "Hủy"), sc(204), sc(102), sc(74), sc(26), IDCANCEL, false);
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
            if (LOWORD(wp) == IDOK) {
                st->enabled = (SendMessageW(st->chk, BM_GETCHECK, 0, 0) == BST_CHECKED);
                st->kbps = std::strtoull(get_window_text_utf8(st->ed).c_str(), nullptr, 10);
                st->ok = true;
                st->done = true;
                return 0;
            }
            if (LOWORD(wp) == IDCANCEL) { st->done = true; return 0; }
            break;
        case WM_CLOSE:
            if (st) st->done = true;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
} // namespace

bool show_speed_limiter_dialog(HWND owner, bool& in_out_enabled, uint64_t& in_out_kbps) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = speed_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_SpeedDlg";
        RegisterClassExW(&wc);
        reg = true;
    }

    SpeedDlgState st;
    st.enabled = in_out_enabled;
    st.kbps = in_out_kbps > 0 ? in_out_kbps : 500;
    HWND dlg = create_dialog_window(owner, L"OpenDM_SpeedDlg", tr("Speed Limiter Settings", "Cài đặt giới hạn tốc độ"),
                                    292, 140, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, &st);
    run_modal_loop(dlg, owner, st.done);
    if (st.ok) {
        in_out_enabled = st.enabled;
        in_out_kbps = st.kbps;
    }
    return st.ok;
}

// ---------------- Confirm Delete Dialog ----------------
namespace {
struct ConfirmDeleteDlgState {
    HWND chk_disk = nullptr;
    std::vector<DownloadItem> items;
    bool delete_from_disk = false;
    bool accepted = false;
    bool done = false;
};

LRESULT CALLBACK confirm_delete_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<ConfirmDeleteDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<ConfirmDeleteDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

            int s = scale_dpi(hwnd, 100);
            auto sc = [&](int v) { return MulDiv(v, s, 100); };

            bool has_active = false;
            for (const auto& it : st->items) {
                if (it.status == DownloadStatus::Downloading || it.status == DownloadStatus::Probing) {
                    has_active = true;
                    break;
                }
            }

            std::string prompt = (st->items.size() == 1)
                ? tr("Are you sure you want to delete this download from the list?",
                     "Bạn có chắc muốn xóa mục tải này khỏi danh sách?")
                : (tr("Are you sure you want to delete ", "Bạn có chắc muốn xóa ") +
                   std::to_string(st->items.size()) +
                   tr(" selected downloads from the list?", " mục tải đã chọn khỏi danh sách?"));
            create_label(hwnd, prompt, sc(14), sc(12), sc(392), sc(20));

            HWND lbl_fn = nullptr;
            if (st->items.size() == 1) {
                lbl_fn = create_label_ellipsis(hwnd, st->items[0].filename, sc(14), sc(36), sc(392), sc(18));
                if (has_active) {
                    create_label(hwnd, tr("Active downloads will be stopped.", "Các tệp đang tải sẽ bị dừng."),
                                 sc(14), sc(58), sc(392), sc(18));
                }
            } else if (has_active) {
                create_label(hwnd, tr("Active downloads will be stopped.", "Các tệp đang tải sẽ bị dừng."),
                             sc(14), sc(38), sc(392), sc(18));
            }

            st->chk_disk = create_checkbox(
                hwnd,
                tr("Also delete downloaded file(s) from disk", "Xóa luôn tệp đã tải khỏi ổ đĩa"),
                sc(14), sc(84), sc(392), sc(20), 601, st->delete_from_disk);

            bool def_cancel = st->delete_from_disk;
            create_button(hwnd, tr("Delete", "Xóa"), sc(230), sc(120), sc(84), sc(26), IDOK, !def_cancel);
            create_button(hwnd, tr("Cancel", "Hủy"), sc(322), sc(120), sc(84), sc(26), IDCANCEL, def_cancel);

            apply_window_theme(hwnd, true);
            apply_dialog_controls_theme(hwnd);
            if (lbl_fn) {
                SendMessageW(lbl_fn, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_bold_font(hwnd)), TRUE);
            }
            SetFocus(GetDlgItem(hwnd, def_cancel ? IDCANCEL : IDOK));
            return 0;
        }
        case WM_ERASEBKGND:
            if (handle_themed_erase_bkgnd(hwnd, reinterpret_cast<HDC>(wp), false)) return 1;
            break;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            return handle_themed_ctlcolor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        case WM_COMMAND:
            if (!st) break;
            if (LOWORD(wp) == IDOK) {
                st->delete_from_disk = (SendMessageW(st->chk_disk, BM_GETCHECK, 0, 0) == BST_CHECKED);
                st->accepted = true;
                st->done = true;
                return 0;
            }
            if (LOWORD(wp) == IDCANCEL) {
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

bool show_confirm_delete_dialog(HWND owner, const std::vector<DownloadItem>& items, bool& in_out_delete_from_disk) {
    if (items.empty()) return false;
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = confirm_delete_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_ConfirmDeleteDlg";
        RegisterClassExW(&wc);
        reg = true;
    }

    ConfirmDeleteDlgState st;
    st.items = items;
    st.delete_from_disk = in_out_delete_from_disk;
    HWND dlg = create_dialog_window(owner, L"OpenDM_ConfirmDeleteDlg",
                                    tr("Confirm Delete", "Xác nhận xóa"),
                                    420, 160, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, &st);
    run_modal_loop(dlg, owner, st.done);
    if (st.accepted) {
        in_out_delete_from_disk = st.delete_from_disk;
    }
    return st.accepted;
}

} // namespace opendm::ui
