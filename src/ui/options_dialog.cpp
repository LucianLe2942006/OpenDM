#include "options_dialog.h"
#include "theme.h"
#include "ui_helpers.h"
#include "../common/browser_integration.h"
#include "../common/i18n.h"
#include "../common/storage.h"
#include "../common/utf8.h"

#include <commctrl.h>
#include <shellapi.h>

namespace opendm::ui {

namespace {

struct OptionsDlgState {
    DownloadManager* mgr = nullptr;
    AppSettings settings;
    HWND tab = nullptr;
    int active_tab = 0;

    // Tab 0: General
    HWND chk_startup = nullptr;
    HWND chk_start_min = nullptr;
    HWND chk_min_tray = nullptr;
    HWND chk_clipboard = nullptr;
    HWND chk_drop_target = nullptr;
    HWND chk_portable = nullptr;
    HWND lbl_lang = nullptr;
    HWND cb_lang = nullptr;
    HWND lbl_theme = nullptr;
    HWND cb_theme = nullptr;
    HWND chk_glass = nullptr;
    HWND btn_install_ext = nullptr;

    // Tab 1: File Types
    HWND lbl_ext = nullptr;
    HWND ed_ext = nullptr;
    HWND lbl_excl = nullptr;
    HWND ed_excl = nullptr;

    // Tab 2: Save To & Categories
    HWND lbl_defdir = nullptr;
    HWND ed_defdir = nullptr;
    HWND btn_defdir = nullptr;
    HWND lbl_tmpdir = nullptr;
    HWND ed_tmpdir = nullptr;
    HWND btn_tmpdir = nullptr;
    HWND lbl_cat = nullptr;
    HWND cb_cat = nullptr;
    HWND btn_cat_add = nullptr;
    HWND btn_cat_del = nullptr;
    HWND lbl_catdir = nullptr;
    HWND ed_catdir = nullptr;
    HWND btn_catdir = nullptr;
    HWND lbl_catext = nullptr;
    HWND ed_catext = nullptr;
    int cur_cat_idx = 0;

    // Tab 3: Connection
    HWND lbl_conns = nullptr;
    HWND cb_conns = nullptr;
    HWND lbl_timeout = nullptr;
    HWND ed_timeout = nullptr;
    HWND lbl_retries = nullptr;
    HWND ed_retries = nullptr;
    HWND lbl_ua = nullptr;
    HWND ed_ua = nullptr;

    // Tab 4: Proxy / Socks
    HWND cb_proxy_mode = nullptr;
    HWND lbl_phost = nullptr;
    HWND ed_phost = nullptr;
    HWND lbl_pport = nullptr;
    HWND ed_pport = nullptr;
    HWND lbl_puser = nullptr;
    HWND ed_puser = nullptr;
    HWND lbl_ppass = nullptr;
    HWND ed_ppass = nullptr;
    HWND lbl_pbypass = nullptr;
    HWND ed_pbypass = nullptr;

    // Tab 5: Completion & Antivirus
    HWND chk_sound = nullptr;
    HWND chk_comp_dlg = nullptr;
    HWND lbl_dup = nullptr;
    HWND cb_dup = nullptr;
    HWND lbl_av_path = nullptr;
    HWND ed_av_path = nullptr;
    HWND btn_av_browse = nullptr;
    HWND lbl_av_args = nullptr;
    HWND ed_av_args = nullptr;

    // Tab 6: Site Logins
    HWND lb_logins = nullptr;
    HWND lbl_lhost = nullptr;
    HWND ed_lhost = nullptr;
    HWND lbl_luser = nullptr;
    HWND ed_luser = nullptr;
    HWND lbl_lpass = nullptr;
    HWND ed_lpass = nullptr;
    HWND btn_ladd = nullptr;
    HWND btn_ldel = nullptr;

    // Tab 7: Host Limits
    HWND lb_limits = nullptr;
    HWND lbl_hhost = nullptr;
    HWND ed_hhost = nullptr;
    HWND lbl_hconns = nullptr;
    HWND cb_hconns = nullptr;
    HWND btn_hadd = nullptr;
    HWND btn_hdel = nullptr;

    bool saved = false;
    bool done = false;
};

static void refresh_cat_combo(OptionsDlgState* st, int sel_idx) {
    SendMessageW(st->cb_cat, CB_RESETCONTENT, 0, 0);
    for (const auto& c : st->settings.categories) {
        SendMessageW(st->cb_cat, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(utf8_to_wide(category_to_localized_label(c.name)).c_str()));
    }
    if (st->settings.categories.empty()) {
        st->cur_cat_idx = -1;
        set_window_text_utf8(st->ed_catdir, "");
        set_window_text_utf8(st->ed_catext, "");
        return;
    }
    if (sel_idx < 0 || static_cast<size_t>(sel_idx) >= st->settings.categories.size()) sel_idx = 0;
    st->cur_cat_idx = sel_idx;
    SendMessageW(st->cb_cat, CB_SETCURSEL, sel_idx, 0);
    set_window_text_utf8(st->ed_catdir, st->settings.categories[static_cast<size_t>(sel_idx)].default_dir);
    set_window_text_utf8(st->ed_catext, st->settings.categories[static_cast<size_t>(sel_idx)].extensions);
}

static void refresh_logins_list(OptionsDlgState* st) {
    SendMessageW(st->lb_logins, LB_RESETCONTENT, 0, 0);
    for (const auto& l : st->settings.site_logins) {
        std::string row = l.host_pattern + "   (" + l.username + ")";
        SendMessageW(st->lb_logins, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(row).c_str()));
    }
}

static void refresh_limits_list(OptionsDlgState* st) {
    SendMessageW(st->lb_limits, LB_RESETCONTENT, 0, 0);
    for (const auto& h : st->settings.host_connection_rules) {
        std::string row = h.host_pattern + "   ->   " + std::to_string(h.max_connections) +
                          tr(" connections", " kết nối");
        SendMessageW(st->lb_limits, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(row).c_str()));
    }
}

static void switch_opt_tab(OptionsDlgState* st) {
    st->active_tab = TabCtrl_GetCurSel(st->tab);
    auto vis = [&](int t) { return st->active_tab == t ? SW_SHOW : SW_HIDE; };

    for (HWND h : {st->chk_startup, st->chk_start_min, st->chk_min_tray, st->chk_clipboard,
                   st->chk_drop_target, st->chk_portable, st->lbl_lang, st->cb_lang,
                   st->lbl_theme, st->cb_theme, st->chk_glass, st->btn_install_ext}) {
        ShowWindow(h, vis(0));
    }
    for (HWND h : {st->lbl_ext, st->ed_ext, st->lbl_excl, st->ed_excl}) {
        ShowWindow(h, vis(1));
    }
    for (HWND h : {st->lbl_defdir, st->ed_defdir, st->btn_defdir, st->lbl_tmpdir, st->ed_tmpdir,
                   st->btn_tmpdir, st->lbl_cat, st->cb_cat, st->btn_cat_add, st->btn_cat_del,
                   st->lbl_catdir, st->ed_catdir, st->btn_catdir, st->lbl_catext, st->ed_catext}) {
        ShowWindow(h, vis(2));
    }
    for (HWND h : {st->lbl_conns, st->cb_conns, st->lbl_timeout, st->ed_timeout,
                   st->lbl_retries, st->ed_retries, st->lbl_ua, st->ed_ua}) {
        ShowWindow(h, vis(3));
    }
    for (HWND h : {st->cb_proxy_mode, st->lbl_phost, st->ed_phost, st->lbl_pport, st->ed_pport,
                   st->lbl_puser, st->ed_puser, st->lbl_ppass, st->ed_ppass,
                   st->lbl_pbypass, st->ed_pbypass}) {
        ShowWindow(h, vis(4));
    }
    for (HWND h : {st->chk_sound, st->chk_comp_dlg, st->lbl_dup, st->cb_dup,
                   st->lbl_av_path, st->ed_av_path, st->btn_av_browse,
                   st->lbl_av_args, st->ed_av_args}) {
        ShowWindow(h, vis(5));
    }
    for (HWND h : {st->lb_logins, st->lbl_lhost, st->ed_lhost, st->lbl_luser, st->ed_luser,
                   st->lbl_lpass, st->ed_lpass, st->btn_ladd, st->btn_ldel}) {
        ShowWindow(h, vis(6));
    }
    for (HWND h : {st->lb_limits, st->lbl_hhost, st->ed_hhost, st->lbl_hconns, st->cb_hconns,
                   st->btn_hadd, st->btn_hdel}) {
        ShowWindow(h, vis(7));
    }
}

static void apply_startup_registry(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        return;
    }
    if (enable) {
        wchar_t exe[MAX_PATH * 2]{};
        GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
        std::wstring val = std::wstring(L"\"") + exe + L"\" --minimized";
        RegSetValueExW(hKey, L"OpenDM", 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()),
                       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hKey, L"OpenDM");
    }
    RegCloseKey(hKey);
}

LRESULT CALLBACK options_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<OptionsDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<OptionsDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

            int s = scale_dpi(hwnd, 100);
            auto sc = [&](int v) { return MulDiv(v, s, 100); };

            st->tab = CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                                      sc(10), sc(8), sc(552), sc(364), hwnd,
                                      reinterpret_cast<HMENU>(801), GetModuleHandleW(nullptr), nullptr);
            SendMessageW(st->tab, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_font(hwnd)), TRUE);
            const char* en_tabs[8] = {"General", "File Types", "Save To", "Connection", "Proxy", "Completion", "Site Logins", "Host Limits"};
            const char* vi_tabs[8] = {"Chung", "Loại tệp", "Lưu vào", "Kết nối", "Proxy", "Hoàn tất", "Đăng nhập", "Giới hạn host"};
            for (int i = 0; i < 8; ++i) {
                std::wstring tname = utf8_to_wide(tr(en_tabs[i], vi_tabs[i]));
                TCITEMW ti{};
                ti.mask = TCIF_TEXT;
                ti.pszText = const_cast<LPWSTR>(tname.c_str());
                TabCtrl_InsertItem(st->tab, i, &ti);
            }

            // Tab 0: General
            st->chk_startup = create_checkbox(hwnd, tr("Launch OpenDM on Windows startup", "Khởi chạy OpenDM cùng Windows"), sc(24), sc(42), sc(360), sc(20), 810, st->settings.launch_at_startup);
            st->chk_start_min = create_checkbox(hwnd, tr("Start minimized to system tray", "Thu nhỏ xuống khay hệ thống khi khởi động"), sc(24), sc(67), sc(360), sc(20), 811, st->settings.start_minimized);
            st->chk_min_tray = create_checkbox(hwnd, tr("Minimize main window to system tray", "Thu nhỏ cửa sổ chính xuống khay hệ thống"), sc(24), sc(92), sc(360), sc(20), 812, st->settings.minimize_to_tray);
            st->chk_clipboard = create_checkbox(hwnd, tr("Monitor clipboard for downloadable URLs", "Theo dõi bộ nhớ tạm để bắt liên kết tải"), sc(24), sc(117), sc(380), sc(20), 813, st->settings.clipboard_monitor);
            st->chk_drop_target = create_checkbox(hwnd, tr("Show floating Drop Target window", "Hiện cửa sổ nổi thả URL"), sc(24), sc(142), sc(360), sc(20), 814, st->settings.show_drop_target);
            st->chk_portable = create_checkbox(hwnd, tr("Portable mode (create portable.flag next to OpenDM.exe)", "Chế độ di động (tạo portable.flag cạnh OpenDM.exe)"), sc(24), sc(167), sc(440), sc(20), 815, st->settings.portable_mode);

            st->lbl_lang = create_label(hwnd, tr("Language:", "Ngôn ngữ:"), sc(24), sc(201), sc(84), sc(18));
            st->cb_lang = create_combo(hwnd, sc(110), sc(197), sc(126), sc(100), 817, true);
            SendMessageW(st->cb_lang, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"English"));
            SendMessageW(st->cb_lang, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Tiếng Việt"));
            SendMessageW(st->cb_lang, CB_SETCURSEL, st->settings.language == "vi" ? 1 : 0, 0);

            st->lbl_theme = create_label(hwnd, tr("Theme:", "Giao diện:"), sc(252), sc(201), sc(80), sc(18));
            st->cb_theme = create_combo(hwnd, sc(336), sc(197), sc(150), sc(120), 818, true);
            SendMessageW(st->cb_theme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Light", "Sáng")).c_str()));
            SendMessageW(st->cb_theme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Dark", "Tối")).c_str()));
            SendMessageW(st->cb_theme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("System (Auto)", "Theo hệ thống")).c_str()));
            SendMessageW(st->cb_theme, CB_SETCURSEL, static_cast<int>(st->settings.theme_mode), 0);

            st->chk_glass = create_checkbox(
                hwnd,
                tr("Enable Liquid Glass chrome (Windows 10/11)", "Bật hiệu ứng Kính lỏng Liquid Glass (Windows 10/11)"),
                sc(24), sc(232), sc(440), sc(20), 819, st->settings.liquid_glass);
            if (!is_liquid_glass_supported()) {
                EnableWindow(st->chk_glass, FALSE);
            }

            st->btn_install_ext = create_button(
                hwnd,
                tr("Setup Browser Extension (Chrome / Edge / Firefox)...", "Cài đặt Tiện ích trình duyệt (Chrome / Edge / Cốc Cốc / Firefox)..."),
                sc(24), sc(268), sc(420), sc(28), 816);

            // Tab 1: File Types
            st->lbl_ext = create_label(hwnd, tr("Automatically intercept these file types (space-separated):", "Tự động bắt các đuôi tệp sau (cách nhau bởi dấu cách):"), sc(24), sc(44), sc(450), sc(18));
            st->ed_ext = create_edit(hwnd, st->settings.intercepted_extensions, sc(24), sc(66), sc(466), sc(84), 820,
                                     ES_MULTILINE | ES_WANTRETURN | WS_VSCROLL);
            st->lbl_excl = create_label(hwnd, tr("Do not intercept downloads from these sites (one host/wildcard per line):", "Không tự động bắt tải từ các trang sau (mỗi tên miền một dòng):"), sc(24), sc(162), sc(460), sc(18));
            st->ed_excl = create_edit(hwnd, st->settings.excluded_sites, sc(24), sc(184), sc(466), sc(112), 821,
                                      ES_MULTILINE | ES_WANTRETURN | WS_VSCROLL);

            // Tab 2: Save To & Categories
            st->lbl_defdir = create_label(hwnd, tr("Default download directory:", "Thư mục tải mặc định:"), sc(24), sc(46), sc(260), sc(18));
            st->ed_defdir = create_edit(hwnd, st->settings.default_save_dir, sc(24), sc(68), sc(480), sc(22), 830);
            st->btn_defdir = create_button(hwnd, "...", sc(510), sc(68), sc(36), sc(22), 831);

            st->lbl_tmpdir = create_label(hwnd, tr("Temporary directory (HLS segments):", "Thư mục tạm (phân đoạn HLS):"), sc(24), sc(102), sc(280), sc(18));
            st->ed_tmpdir = create_edit(hwnd, st->settings.temp_dir, sc(24), sc(124), sc(480), sc(22), 832);
            st->btn_tmpdir = create_button(hwnd, "...", sc(510), sc(124), sc(36), sc(22), 833);

            st->lbl_cat = create_label(hwnd, tr("Category:", "Phân loại:"), sc(24), sc(162), sc(110), sc(18));
            st->cb_cat = create_combo(hwnd, sc(24), sc(184), sc(200), sc(160), 834, true);
            st->btn_cat_add = create_button(hwnd, tr("Add Category...", "Thêm phân loại..."), sc(234), sc(183), sc(146), sc(24), 837);
            st->btn_cat_del = create_button(hwnd, tr("Delete Category", "Xóa phân loại"), sc(386), sc(183), sc(124), sc(24), 838);

            st->lbl_catdir = create_label(hwnd, tr("Category folder:", "Thư mục phân loại:"), sc(24), sc(218), sc(150), sc(18));
            st->ed_catdir = create_edit(hwnd, "", sc(24), sc(238), sc(480), sc(22), 835);
            st->btn_catdir = create_button(hwnd, "...", sc(510), sc(238), sc(36), sc(22), 836);

            st->lbl_catext = create_label(hwnd, tr("Category file extensions (space-separated):", "Đuôi tệp thuộc phân loại (cách nhau dấu cách):"), sc(24), sc(272), sc(360), sc(18));
            st->ed_catext = create_edit(hwnd, "", sc(24), sc(292), sc(522), sc(22), 839);
            refresh_cat_combo(st, 0);

            // Tab 3: Connection
            st->lbl_conns = create_label(hwnd, tr("Default max connections per download:", "Số kết nối tối đa mặc định mỗi lượt tải:"), sc(24), sc(48), sc(250), sc(18));
            st->cb_conns = create_combo(hwnd, sc(280), sc(45), sc(80), sc(160), 840, true);
            int choices[] = {1, 2, 4, 8, 16, 24, 32};
            int sel_c = 3;
            for (int i = 0; i < 7; ++i) {
                SendMessageW(st->cb_conns, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(std::to_wstring(choices[i]).c_str()));
                if (choices[i] == st->settings.default_connections) sel_c = i;
            }
            SendMessageW(st->cb_conns, CB_SETCURSEL, sel_c, 0);

            st->lbl_timeout = create_label(hwnd, tr("Connect timeout (seconds):", "Thời gian chờ kết nối (giây):"), sc(24), sc(82), sc(220), sc(18));
            st->ed_timeout = create_edit(hwnd, std::to_string(st->settings.connect_timeout_sec), sc(280), sc(79), sc(80), sc(22), 841, ES_NUMBER);

            st->lbl_retries = create_label(hwnd, tr("Max retries on transient errors:", "Số lần thử lại tối đa khi gặp lỗi:"), sc(24), sc(116), sc(220), sc(18));
            st->ed_retries = create_edit(hwnd, std::to_string(st->settings.max_retries), sc(280), sc(113), sc(80), sc(22), 842, ES_NUMBER);

            st->lbl_ua = create_label(hwnd, tr("Default User-Agent:", "User-Agent mặc định:"), sc(24), sc(152), sc(200), sc(18));
            st->ed_ua = create_edit(hwnd, st->settings.user_agent, sc(24), sc(174), sc(464), sc(22), 843);

            // Tab 4: Proxy
            st->cb_proxy_mode = create_combo(hwnd, sc(24), sc(46), sc(260), sc(120), 850, true);
            SendMessageW(st->cb_proxy_mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Use system proxy settings", "Dùng cài đặt proxy hệ thống")).c_str()));
            SendMessageW(st->cb_proxy_mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("No proxy (direct connection)", "Không dùng proxy (kết nối trực tiếp)")).c_str()));
            SendMessageW(st->cb_proxy_mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Manual HTTP/HTTPS proxy", "Cấu hình proxy HTTP/HTTPS thủ công")).c_str()));
            SendMessageW(st->cb_proxy_mode, CB_SETCURSEL, static_cast<int>(st->settings.proxy_mode), 0);

            st->lbl_phost = create_label(hwnd, tr("Proxy host:", "Máy chủ proxy:"), sc(24), sc(84), sc(100), sc(18));
            st->ed_phost = create_edit(hwnd, st->settings.proxy_host, sc(130), sc(81), sc(220), sc(22), 851);
            st->lbl_pport = create_label(hwnd, tr("Port:", "Cổng:"), sc(360), sc(84), sc(42), sc(18));
            st->ed_pport = create_edit(hwnd, std::to_string(st->settings.proxy_port), sc(404), sc(81), sc(76), sc(22), 852, ES_NUMBER);

            st->lbl_puser = create_label(hwnd, tr("Username:", "Tên đăng nhập:"), sc(24), sc(118), sc(100), sc(18));
            st->ed_puser = create_edit(hwnd, st->settings.proxy_user, sc(130), sc(115), sc(180), sc(22), 853);
            st->lbl_ppass = create_label(hwnd, tr("Password:", "Mật khẩu:"), sc(24), sc(152), sc(100), sc(18));
            st->ed_ppass = create_edit(hwnd, st->settings.proxy_pass, sc(130), sc(149), sc(180), sc(22), 854, ES_PASSWORD);
            st->lbl_pbypass = create_label(hwnd, tr("Proxy bypass hosts (semicolon-separated):", "Bỏ qua proxy cho các host (cách nhau dấu chấm phẩy):"), sc(24), sc(188), sc(400), sc(18));
            st->ed_pbypass = create_edit(hwnd, st->settings.proxy_bypass, sc(24), sc(210), sc(522), sc(22), 855);

            // Tab 5: Completion & Antivirus
            st->chk_sound = create_checkbox(hwnd, tr("Play sound notification when download finishes", "Phát âm thanh thông báo khi tải xong"), sc(24), sc(48), sc(420), sc(20), 860, st->settings.sound_enabled);
            st->chk_comp_dlg = create_checkbox(hwnd, tr("Show Download Complete dialog", "Hiện hộp thoại Tải xuống hoàn tất"), sc(24), sc(76), sc(380), sc(20), 861, st->settings.show_complete_dialog);

            st->lbl_dup = create_label(hwnd, tr("When downloading a duplicate URL:", "Khi gặp liên kết tải bị trùng:"), sc(24), sc(114), sc(240), sc(18));
            st->cb_dup = create_combo(hwnd, sc(270), sc(110), sc(240), sc(130), 862, true);
            SendMessageW(st->cb_dup, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Ask what to do", "Hỏi người dùng")).c_str()));
            SendMessageW(st->cb_dup, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Auto-rename new copy", "Tự đổi tên bản mới")).c_str()));
            SendMessageW(st->cb_dup, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Overwrite existing", "Ghi đè tệp cũ")).c_str()));
            SendMessageW(st->cb_dup, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(tr("Resume or open existing", "Tiếp tục hoặc mở tệp cũ")).c_str()));
            SendMessageW(st->cb_dup, CB_SETCURSEL, static_cast<int>(st->settings.duplicate_policy), 0);

            st->lbl_av_path = create_label(hwnd, tr("Post-download antivirus / virus scanner (.exe):", "Trình quét virus sau khi tải xong (.exe):"), sc(24), sc(154), sc(420), sc(18));
            st->ed_av_path = create_edit(hwnd, st->settings.antivirus_path, sc(24), sc(176), sc(480), sc(22), 863);
            st->btn_av_browse = create_button(hwnd, "...", sc(510), sc(176), sc(36), sc(22), 864);
            st->lbl_av_args = create_label(hwnd, tr("Scanner arguments (%f = file path):", "Tham số dòng lệnh (%f = đường dẫn tệp):"), sc(24), sc(212), sc(340), sc(18));
            st->ed_av_args = create_edit(hwnd, st->settings.antivirus_args, sc(24), sc(234), sc(522), sc(22), 865);

            // Tab 6: Site Logins
            st->lb_logins = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                            WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                                            sc(24), sc(46), sc(522), sc(146), hwnd,
                                            reinterpret_cast<HMENU>(870), GetModuleHandleW(nullptr), nullptr);
            SendMessageW(st->lb_logins, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_font(hwnd)), TRUE);
            refresh_logins_list(st);

            st->lbl_lhost = create_label(hwnd, tr("Host / pattern:", "Tên miền / mẫu:"), sc(24), sc(206), sc(120), sc(18));
            st->ed_lhost = create_edit(hwnd, "", sc(150), sc(203), sc(260), sc(22), 871);
            set_edit_cue_banner(st->ed_lhost, "e.g. *.example.com");
            st->lbl_luser = create_label(hwnd, tr("Username:", "Tên đăng nhập:"), sc(24), sc(238), sc(120), sc(18));
            st->ed_luser = create_edit(hwnd, "", sc(150), sc(235), sc(260), sc(22), 872);
            st->lbl_lpass = create_label(hwnd, tr("Password:", "Mật khẩu:"), sc(24), sc(270), sc(120), sc(18));
            st->ed_lpass = create_edit(hwnd, "", sc(150), sc(267), sc(260), sc(22), 873, ES_PASSWORD);
            st->btn_ladd = create_button(hwnd, tr("Add / Update", "Thêm / Cập nhật"), sc(422), sc(203), sc(124), sc(26), 874);
            st->btn_ldel = create_button(hwnd, tr("Remove Selected", "Xóa mục chọn"), sc(422), sc(236), sc(124), sc(26), 875);

            // Tab 7: Host Limits
            st->lb_limits = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                            WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                                            sc(24), sc(46), sc(522), sc(166), hwnd,
                                            reinterpret_cast<HMENU>(880), GetModuleHandleW(nullptr), nullptr);
            SendMessageW(st->lb_limits, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_font(hwnd)), TRUE);
            refresh_limits_list(st);

            st->lbl_hhost = create_label(hwnd, tr("Host / pattern:", "Tên miền / mẫu:"), sc(24), sc(228), sc(120), sc(18));
            st->ed_hhost = create_edit(hwnd, "", sc(150), sc(225), sc(260), sc(22), 881);
            set_edit_cue_banner(st->ed_hhost, "e.g. rapidhost.example.com");
            st->lbl_hconns = create_label(hwnd, tr("Max connections:", "Số kết nối tối đa:"), sc(24), sc(260), sc(120), sc(18));
            st->cb_hconns = create_combo(hwnd, sc(150), sc(257), sc(90), sc(150), 882, true);
            for (int c : {1, 2, 4, 8, 16, 24, 32}) {
                SendMessageW(st->cb_hconns, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(std::to_wstring(c).c_str()));
            }
            SendMessageW(st->cb_hconns, CB_SETCURSEL, 1, 0); // default 2
            st->btn_hadd = create_button(hwnd, tr("Add / Update", "Thêm / Cập nhật"), sc(422), sc(225), sc(124), sc(26), 883);
            st->btn_hdel = create_button(hwnd, tr("Remove Selected", "Xóa mục chọn"), sc(422), sc(258), sc(124), sc(26), 884);

            create_button(hwnd, tr("OK", "Đồng ý"), sc(392), sc(384), sc(80), sc(26), IDOK, true);
            create_button(hwnd, tr("Cancel", "Hủy"), sc(480), sc(384), sc(80), sc(26), IDCANCEL, false);

            apply_window_theme(hwnd, true);
            apply_dialog_controls_theme(hwnd);
            switch_opt_tab(st);
            return 0;
        }
        case WM_ERASEBKGND:
            if (handle_themed_erase_bkgnd(hwnd, reinterpret_cast<HDC>(wp), false)) return 1;
            break;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
            if (st) {
                return handle_themed_ctlcolor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp), st->tab);
            }
            break;
        case WM_NOTIFY:
            if (st) {
                auto* hdr = reinterpret_cast<NMHDR*>(lp);
                if (hdr && hdr->idFrom == 801 && hdr->code == TCN_SELCHANGE) {
                    switch_opt_tab(st);
                }
            }
            return 0;
        case WM_COMMAND:
            if (!st) break;
            switch (LOWORD(wp)) {
                case 816: {
                    std::wstring exe_dir = get_exe_dir_w();
                    std::wstring host_exe = join_path_w(exe_dir, L"OpenDMHost.exe");
                    std::string err;
                    if (!register_browser_native_hosts(host_exe, &err)) {
                        std::string msg = std::string(tr(
                            "Could not register Browser Native Host:\n",
                            "Không thể đăng ký Native Host cho trình duyệt:\n")) + err;
                        MessageBoxW(hwnd, utf8_to_wide(msg).c_str(), L"OpenDM", MB_OK | MB_ICONERROR);
                        return 0;
                    }
                    std::wstring ext_dir = find_extension_dir_w();
                    auto browsers = detect_installed_chromium_browsers();
                    std::string ext_dir_utf8 = ext_dir.empty() ? std::string("(extension)") : wide_to_utf8(ext_dir);
                    std::string guide =
                        std::string(tr(
                            "Native Host registered automatically (fixed ID: ",
                            "Đã đăng ký Native Host tự động (ID cố định: ")) +
                        kOpenDMExtensionId + ").\n\n" +
                        tr("Easy 2-step installation:\n"
                           "1. Turn ON \"Developer mode\" on your browser's Extensions page.\n"
                           "2. Drag & drop the highlighted \"extension\" folder into the browser:\n    ",
                           "2 bước cài tiện ích siêu nhanh:\n"
                           "1. Bật \"Chế độ dành cho nhà phát triển\" (Developer mode) trên trang Tiện ích.\n"
                           "2. Kéo-thả thư mục \"extension\" (được bôi xanh) vào cửa sổ trình duyệt:\n    ") +
                        ext_dir_utf8 + "\n\n" +
                        (!browsers.empty()
                            ? (std::string(tr("Open ", "Mở ")) + browsers[0].name +
                               tr(" Extensions page and this folder right now?", " và thư mục tiện ích ngay bây giờ?"))
                            : std::string(tr("Open this extension folder in Explorer now?", "Mở ngay thư mục tiện ích này trong Explorer?")));
                    int choice = MessageBoxW(hwnd, utf8_to_wide(guide).c_str(), L"OpenDM", MB_YESNO | MB_ICONINFORMATION);
                    if (choice == IDYES) {
                        if (!browsers.empty()) {
                            launch_browser_extensions_helper(browsers[0], ext_dir);
                        } else if (!ext_dir.empty()) {
                            open_folder_selected_in_explorer(ext_dir);
                        }
                    }
                    return 0;
                }
                case 831: {
                    std::string p = browse_for_folder_utf8(hwnd, tr("Default Download Folder", "Thư mục tải mặc định"), get_window_text_utf8(st->ed_defdir));
                    if (!p.empty()) set_window_text_utf8(st->ed_defdir, p);
                    return 0;
                }
                case 833: {
                    std::string p = browse_for_folder_utf8(hwnd, tr("Temporary Folder", "Thư mục tạm"), get_window_text_utf8(st->ed_tmpdir));
                    if (!p.empty()) set_window_text_utf8(st->ed_tmpdir, p);
                    return 0;
                }
                case 834:
                    if (HIWORD(wp) == CBN_SELCHANGE) {
                        if (st->cur_cat_idx >= 0 && static_cast<size_t>(st->cur_cat_idx) < st->settings.categories.size()) {
                            st->settings.categories[static_cast<size_t>(st->cur_cat_idx)].default_dir = trim_ascii(get_window_text_utf8(st->ed_catdir));
                            st->settings.categories[static_cast<size_t>(st->cur_cat_idx)].extensions = trim_ascii(get_window_text_utf8(st->ed_catext));
                        }
                        int next_idx = static_cast<int>(SendMessageW(st->cb_cat, CB_GETCURSEL, 0, 0));
                        refresh_cat_combo(st, next_idx);
                    }
                    return 0;
                case 836: {
                    std::string p = browse_for_folder_utf8(hwnd, tr("Category Folder", "Thư mục phân loại"), get_window_text_utf8(st->ed_catdir));
                    if (!p.empty()) set_window_text_utf8(st->ed_catdir, p);
                    return 0;
                }
                case 837: {
                    if (st->cur_cat_idx >= 0 && static_cast<size_t>(st->cur_cat_idx) < st->settings.categories.size()) {
                        st->settings.categories[static_cast<size_t>(st->cur_cat_idx)].default_dir = trim_ascii(get_window_text_utf8(st->ed_catdir));
                        st->settings.categories[static_cast<size_t>(st->cur_cat_idx)].extensions = trim_ascii(get_window_text_utf8(st->ed_catext));
                    }
                    std::string name = "Custom " + std::to_string(st->settings.categories.size() + 1);
                    CategoryRule cr;
                    cr.name = name;
                    cr.extensions = "";
                    cr.default_dir = trim_ascii(get_window_text_utf8(st->ed_defdir));
                    st->settings.categories.push_back(std::move(cr));
                    refresh_cat_combo(st, static_cast<int>(st->settings.categories.size()) - 1);
                    return 0;
                }
                case 838: {
                    if (st->settings.categories.size() <= 1) return 0;
                    if (st->cur_cat_idx >= 0 && static_cast<size_t>(st->cur_cat_idx) < st->settings.categories.size()) {
                        st->settings.categories.erase(st->settings.categories.begin() + st->cur_cat_idx);
                        refresh_cat_combo(st, std::max(0, st->cur_cat_idx - 1));
                    }
                    return 0;
                }
                case 864: {
                    std::string p = open_file_dialog_utf8(hwnd, L"Executables (*.exe;*.bat;*.cmd)\0*.exe;*.bat;*.cmd\0All Files (*.*)\0*.*\0",
                                                          tr("Select Antivirus Scanner", "Chọn trình quét virus"));
                    if (!p.empty()) set_window_text_utf8(st->ed_av_path, p);
                    return 0;
                }
                case 870:
                    if (HIWORD(wp) == LBN_SELCHANGE) {
                        int sel = static_cast<int>(SendMessageW(st->lb_logins, LB_GETCURSEL, 0, 0));
                        if (sel >= 0 && static_cast<size_t>(sel) < st->settings.site_logins.size()) {
                            const auto& r = st->settings.site_logins[static_cast<size_t>(sel)];
                            set_window_text_utf8(st->ed_lhost, r.host_pattern);
                            set_window_text_utf8(st->ed_luser, r.username);
                            set_window_text_utf8(st->ed_lpass, r.password);
                        }
                    }
                    return 0;
                case 874: {
                    std::string hp = trim_ascii(get_window_text_utf8(st->ed_lhost));
                    std::string un = get_window_text_utf8(st->ed_luser);
                    std::string pw = get_window_text_utf8(st->ed_lpass);
                    if (hp.empty()) return 0;
                    bool updated = false;
                    for (auto& r : st->settings.site_logins) {
                        if (ascii_lower(r.host_pattern) == ascii_lower(hp)) {
                            r.username = un;
                            r.password = pw;
                            updated = true;
                            break;
                        }
                    }
                    if (!updated) {
                        st->settings.site_logins.push_back({hp, un, pw});
                    }
                    refresh_logins_list(st);
                    return 0;
                }
                case 875: {
                    int sel = static_cast<int>(SendMessageW(st->lb_logins, LB_GETCURSEL, 0, 0));
                    if (sel >= 0 && static_cast<size_t>(sel) < st->settings.site_logins.size()) {
                        st->settings.site_logins.erase(st->settings.site_logins.begin() + sel);
                        refresh_logins_list(st);
                    }
                    return 0;
                }
                case 880:
                    if (HIWORD(wp) == LBN_SELCHANGE) {
                        int sel = static_cast<int>(SendMessageW(st->lb_limits, LB_GETCURSEL, 0, 0));
                        if (sel >= 0 && static_cast<size_t>(sel) < st->settings.host_connection_rules.size()) {
                            const auto& r = st->settings.host_connection_rules[static_cast<size_t>(sel)];
                            set_window_text_utf8(st->ed_hhost, r.host_pattern);
                            const int choices[] = {1, 2, 4, 8, 16, 24, 32};
                            int ci = 1;
                            for (int i = 0; i < 7; ++i) {
                                if (choices[i] == r.max_connections) ci = i;
                            }
                            SendMessageW(st->cb_hconns, CB_SETCURSEL, ci, 0);
                        }
                    }
                    return 0;
                case 883: {
                    std::string hp = trim_ascii(get_window_text_utf8(st->ed_hhost));
                    if (hp.empty()) return 0;
                    const int choices[] = {1, 2, 4, 8, 16, 24, 32};
                    int ci = static_cast<int>(SendMessageW(st->cb_hconns, CB_GETCURSEL, 0, 0));
                    int mc = (ci >= 0 && ci < 7) ? choices[ci] : 2;
                    bool updated = false;
                    for (auto& r : st->settings.host_connection_rules) {
                        if (ascii_lower(r.host_pattern) == ascii_lower(hp)) {
                            r.max_connections = mc;
                            updated = true;
                            break;
                        }
                    }
                    if (!updated) {
                        st->settings.host_connection_rules.push_back({hp, mc});
                    }
                    refresh_limits_list(st);
                    return 0;
                }
                case 884: {
                    int sel = static_cast<int>(SendMessageW(st->lb_limits, LB_GETCURSEL, 0, 0));
                    if (sel >= 0 && static_cast<size_t>(sel) < st->settings.host_connection_rules.size()) {
                        st->settings.host_connection_rules.erase(st->settings.host_connection_rules.begin() + sel);
                        refresh_limits_list(st);
                    }
                    return 0;
                }
                case IDOK: {
                    st->settings.launch_at_startup = (SendMessageW(st->chk_startup, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    st->settings.start_minimized = (SendMessageW(st->chk_start_min, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    st->settings.minimize_to_tray = (SendMessageW(st->chk_min_tray, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    st->settings.clipboard_monitor = (SendMessageW(st->chk_clipboard, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    st->settings.show_drop_target = (SendMessageW(st->chk_drop_target, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    st->settings.portable_mode = (SendMessageW(st->chk_portable, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    int lang_idx = static_cast<int>(SendMessageW(st->cb_lang, CB_GETCURSEL, 0, 0));
                    st->settings.language = (lang_idx == 1) ? "vi" : "en";
                    int th_idx = static_cast<int>(SendMessageW(st->cb_theme, CB_GETCURSEL, 0, 0));
                    if (th_idx >= 0 && th_idx <= 2) {
                        st->settings.theme_mode = static_cast<ThemeMode>(th_idx);
                    }
                    st->settings.liquid_glass = (SendMessageW(st->chk_glass, BM_GETCHECK, 0, 0) == BST_CHECKED);

                    st->settings.intercepted_extensions = get_window_text_utf8(st->ed_ext);
                    st->settings.excluded_sites = get_window_text_utf8(st->ed_excl);
                    st->settings.default_save_dir = trim_ascii(get_window_text_utf8(st->ed_defdir));
                    st->settings.temp_dir = trim_ascii(get_window_text_utf8(st->ed_tmpdir));
                    if (st->cur_cat_idx >= 0 && static_cast<size_t>(st->cur_cat_idx) < st->settings.categories.size()) {
                        st->settings.categories[static_cast<size_t>(st->cur_cat_idx)].default_dir = trim_ascii(get_window_text_utf8(st->ed_catdir));
                        st->settings.categories[static_cast<size_t>(st->cur_cat_idx)].extensions = trim_ascii(get_window_text_utf8(st->ed_catext));
                    }

                    int choices[] = {1, 2, 4, 8, 16, 24, 32};
                    int cidx = static_cast<int>(SendMessageW(st->cb_conns, CB_GETCURSEL, 0, 0));
                    if (cidx >= 0 && cidx < 7) st->settings.default_connections = choices[cidx];
                    st->settings.connect_timeout_sec = std::max(3, std::atoi(get_window_text_utf8(st->ed_timeout).c_str()));
                    st->settings.max_retries = std::max(0, std::atoi(get_window_text_utf8(st->ed_retries).c_str()));
                    st->settings.user_agent = trim_ascii(get_window_text_utf8(st->ed_ua));

                    int pm = static_cast<int>(SendMessageW(st->cb_proxy_mode, CB_GETCURSEL, 0, 0));
                    if (pm >= 0 && pm <= 2) st->settings.proxy_mode = static_cast<ProxyMode>(pm);
                    st->settings.proxy_host = trim_ascii(get_window_text_utf8(st->ed_phost));
                    st->settings.proxy_port = std::max(1, std::atoi(get_window_text_utf8(st->ed_pport).c_str()));
                    st->settings.proxy_user = get_window_text_utf8(st->ed_puser);
                    st->settings.proxy_pass = get_window_text_utf8(st->ed_ppass);
                    st->settings.proxy_bypass = trim_ascii(get_window_text_utf8(st->ed_pbypass));

                    st->settings.sound_enabled = (SendMessageW(st->chk_sound, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    st->settings.show_complete_dialog = (SendMessageW(st->chk_comp_dlg, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    int dp = static_cast<int>(SendMessageW(st->cb_dup, CB_GETCURSEL, 0, 0));
                    if (dp >= 0 && dp <= 3) st->settings.duplicate_policy = static_cast<DuplicatePolicy>(dp);
                    st->settings.antivirus_path = trim_ascii(get_window_text_utf8(st->ed_av_path));
                    st->settings.antivirus_args = trim_ascii(get_window_text_utf8(st->ed_av_args));

                    apply_startup_registry(st->settings.launch_at_startup);
                    std::wstring flag = join_path_w(get_exe_dir_w(), L"portable.flag");
                    if (st->settings.portable_mode) {
                        HANDLE hf = CreateFileW(flag.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                        if (hf != INVALID_HANDLE_VALUE) CloseHandle(hf);
                    } else {
                        DeleteFileW(flag.c_str());
                    }

                    st->mgr->update_settings(st->settings);
                    st->saved = true;
                    st->done = true;
                    return 0;
                }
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

bool show_options_dialog(HWND owner, DownloadManager& mgr) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = options_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_OptionsDlg";
        RegisterClassExW(&wc);
        reg = true;
    }

    OptionsDlgState st;
    st.mgr = &mgr;
    st.settings = mgr.get_settings();
    HWND dlg = create_dialog_window(owner, L"OpenDM_OptionsDlg", tr("OpenDM Configuration", "Cấu hình OpenDM"),
                                    572, 424, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, &st);
    run_modal_loop(dlg, owner, st.done);
    return st.saved;
}

} // namespace opendm::ui
