#include "ui_helpers.h"
#include "theme.h"
#include "../common/utf8.h"

#include <commdlg.h>
#include <shlobj.h>
#include <uxtheme.h>
#include <algorithm>
#include <map>

namespace opendm::ui {

namespace {

static HFONT create_dpi_font(int dpi, bool bold) {
    LOGFONTW lf{};
    typedef BOOL (WINAPI* PFN_SpiForDpi)(UINT, UINT, PVOID, UINT, UINT);
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    auto spi_dpi = u32 ? reinterpret_cast<PFN_SpiForDpi>(
        reinterpret_cast<void*>(GetProcAddress(u32, "SystemParametersInfoForDpi"))) : nullptr;

    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    bool got = false;
    if (spi_dpi && dpi > 0) {
        got = spi_dpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, static_cast<UINT>(dpi)) != FALSE;
    }
    if (!got) {
        got = SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0) != FALSE;
    }
    if (got) {
        lf = ncm.lfMessageFont;
    } else {
        wcscpy_s(lf.lfFaceName, L"Segoe UI");
    }

    // Crisp 9.5pt ClearType TrueType font scaled cleanly for the target monitor DPI
    lf.lfHeight = -MulDiv(95, dpi > 0 ? dpi : 96, 720);
    lf.lfWeight = bold ? FW_SEMIBOLD : FW_NORMAL;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfOutPrecision = OUT_TT_PRECIS;
    lf.lfClipPrecision = CLIP_DEFAULT_PRECIS;
    lf.lfPitchAndFamily = DEFAULT_PITCH | FF_SWISS;
    HFONT f = CreateFontIndirectW(&lf);
    if (!f) f = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    return f;
}

} // namespace

int get_window_dpi(HWND hwnd) {
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (hwnd && IsWindow(hwnd)) {
        if (u32) {
            typedef UINT (WINAPI* PFN_GetDpiForWindow)(HWND);
            auto fn = reinterpret_cast<PFN_GetDpiForWindow>(
                reinterpret_cast<void*>(GetProcAddress(u32, "GetDpiForWindow")));
            if (fn) {
                UINT d = fn(hwnd);
                if (d >= 72) return static_cast<int>(d);
            }
        }
    } else if (u32) {
        typedef UINT (WINAPI* PFN_GetDpiForSystem)();
        auto fn_sys = reinterpret_cast<PFN_GetDpiForSystem>(
            reinterpret_cast<void*>(GetProcAddress(u32, "GetDpiForSystem")));
        if (fn_sys) {
            UINT d = fn_sys();
            if (d >= 72) return static_cast<int>(d);
        }
    }
    HDC hdc = GetDC(hwnd);
    int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return dpi > 0 ? dpi : 96;
}

HFONT get_ui_font(HWND hwnd) {
    static std::map<int, HFONT> s_fonts;
    int dpi = get_window_dpi(hwnd);
    auto it = s_fonts.find(dpi);
    if (it != s_fonts.end()) return it->second;
    HFONT f = create_dpi_font(dpi, false);
    s_fonts[dpi] = f;
    return f;
}

HFONT get_ui_bold_font(HWND hwnd) {
    static std::map<int, HFONT> s_bold_fonts;
    int dpi = get_window_dpi(hwnd);
    auto it = s_bold_fonts.find(dpi);
    if (it != s_bold_fonts.end()) return it->second;
    HFONT f = create_dpi_font(dpi, true);
    s_bold_fonts[dpi] = f;
    return f;
}

HBRUSH get_white_brush() {
    static HBRUSH s_br = CreateSolidBrush(RGB(255, 255, 255));
    return s_br;
}

int scale_dpi(HWND hwnd, int px) {
    return MulDiv(px, get_window_dpi(hwnd), 96);
}

void apply_explorer_theme(HWND hwnd) {
    if (hwnd && IsWindow(hwnd)) {
        SetWindowTheme(hwnd, L"Explorer", nullptr);
    }
}

void set_edit_cue_banner(HWND edit, const std::string& placeholder) {
    if (edit && IsWindow(edit)) {
        std::wstring w = utf8_to_wide(placeholder);
        SendMessageW(edit, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(w.c_str()));
    }
}

std::string get_window_text_utf8(HWND hwnd) {
    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return {};
    std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
    int copied = GetWindowTextW(hwnd, buf.data(), len + 1);
    buf.resize(copied > 0 ? static_cast<size_t>(copied) : 0);
    return wide_to_utf8(buf);
}

void set_window_text_utf8(HWND hwnd, const std::string& text) {
    std::wstring w = utf8_to_wide(text);
    SetWindowTextW(hwnd, w.c_str());
}

static void apply_font(HWND h, HWND parent) {
    SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_font(parent ? parent : h)), TRUE);
}

HWND create_label(HWND parent, const std::string& text, int x, int y, int w, int h, int id) {
    HWND hw = CreateWindowExW(0, L"STATIC", utf8_to_wide(text).c_str(),
                              WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
                              x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                              GetModuleHandleW(nullptr), nullptr);
    apply_font(hw, parent);
    return hw;
}

HWND create_label_ellipsis(HWND parent, const std::string& text, int x, int y, int w, int h, int id) {
    HWND hw = CreateWindowExW(0, L"STATIC", utf8_to_wide(text).c_str(),
                              WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX | SS_PATHELLIPSIS,
                              x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                              GetModuleHandleW(nullptr), nullptr);
    apply_font(hw, parent);
    return hw;
}

HWND create_edit(HWND parent, const std::string& text, int x, int y, int w, int h, int id, DWORD extra_style) {
    HWND hw = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", utf8_to_wide(text).c_str(),
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | extra_style,
                              x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                              GetModuleHandleW(nullptr), nullptr);
    apply_font(hw, parent);
    return hw;
}

HWND create_button(HWND parent, const std::string& text, int x, int y, int w, int h, int id, bool is_default) {
    DWORD st = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (is_default ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON);
    HWND hw = CreateWindowExW(0, L"BUTTON", utf8_to_wide(text).c_str(), st,
                              x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                              GetModuleHandleW(nullptr), nullptr);
    apply_font(hw, parent);
    return hw;
}

HWND create_checkbox(HWND parent, const std::string& text, int x, int y, int w, int h, int id, bool checked) {
    HWND hw = CreateWindowExW(0, L"BUTTON", utf8_to_wide(text).c_str(),
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                              x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                              GetModuleHandleW(nullptr), nullptr);
    apply_font(hw, parent);
    if (checked) SendMessageW(hw, BM_SETCHECK, BST_CHECKED, 0);
    return hw;
}

HWND create_groupbox(HWND parent, const std::string& text, int x, int y, int w, int h, int id) {
    HWND hw = CreateWindowExW(0, L"BUTTON", utf8_to_wide(text).c_str(),
                              WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
                              x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                              GetModuleHandleW(nullptr), nullptr);
    apply_font(hw, parent);
    return hw;
}

HWND create_combo(HWND parent, int x, int y, int w, int h, int id, bool dropdown_list) {
    DWORD st = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
               (dropdown_list ? CBS_DROPDOWNLIST : CBS_DROPDOWN);
    HWND hw = CreateWindowExW(0, L"COMBOBOX", L"", st,
                              x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                              GetModuleHandleW(nullptr), nullptr);
    apply_font(hw, parent);
    return hw;
}

HWND create_dialog_window(HWND owner, const wchar_t* cls_name, const std::string& title,
                          int client_w_96, int client_h_96, DWORD style, DWORD ex_style, void* param) {
    int dpi = get_window_dpi(owner);
    int cw = MulDiv(client_w_96, dpi, 96);
    int ch = MulDiv(client_h_96, dpi, 96);
    RECT adj{0, 0, cw, ch};
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    using PFN_AdjustDpi = BOOL (WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    auto fn_adj = u32 ? reinterpret_cast<PFN_AdjustDpi>(
        reinterpret_cast<void*>(GetProcAddress(u32, "AdjustWindowRectExForDpi"))) : nullptr;
    if (!fn_adj || !fn_adj(&adj, style, FALSE, ex_style, static_cast<UINT>(dpi))) {
        AdjustWindowRectEx(&adj, style, FALSE, ex_style);
    }
    int w = adj.right - adj.left;
    int h = adj.bottom - adj.top;

    RECT wa{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = wa.left + ((wa.right - wa.left) - w) / 2;
    int y = wa.top + ((wa.bottom - wa.top) - h) / 2;
    if (owner && IsWindow(owner)) {
        RECT orc{};
        GetWindowRect(owner, &orc);
        x = orc.left + ((orc.right - orc.left) - w) / 2;
        y = orc.top + ((orc.bottom - orc.top) - h) / 2;
    }
    x = std::max<int>(wa.left, std::min<int>(wa.right - w, x));
    y = std::max<int>(wa.top, std::min<int>(wa.bottom - h, y));

    return CreateWindowExW(ex_style, cls_name, utf8_to_wide(title).c_str(), style,
                           x, y, w, h, owner, nullptr, GetModuleHandleW(nullptr), param);
}

LRESULT handle_tab_child_ctlcolor(HDC hdc, HWND ctrl, HWND tab_ctrl, COLORREF text_color) {
    if (!ctrl || !tab_ctrl || !IsWindow(tab_ctrl)) return 0;
    const auto& th = active_theme();
    RECT trc{}, crc{};
    GetWindowRect(tab_ctrl, &trc);
    TabCtrl_AdjustRect(tab_ctrl, FALSE, &trc);
    GetWindowRect(ctrl, &crc);
    POINT pt{(crc.left + crc.right) / 2, (crc.top + crc.bottom) / 2};
    if (PtInRect(&trc, pt)) {
        SetBkMode(hdc, TRANSPARENT);
        SetBkColor(hdc, th.surface_bg);
        SetTextColor(hdc, text_color != CLR_INVALID ? text_color : th.text);
        return reinterpret_cast<LRESULT>(th.br_surface);
    }
    return 0;
}

void run_modal_loop(HWND dlg, HWND owner, const bool& done_flag) {
    if (owner && IsWindow(owner)) {
        EnableWindow(owner, FALSE);
    }
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);

    MSG msg{};
    while (!done_flag && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN) {
            if (msg.wParam == VK_ESCAPE) {
                SendMessageW(dlg, WM_CLOSE, 0, 0);
                continue;
            }
            if (msg.wParam == VK_RETURN) {
                HWND focus = GetFocus();
                DWORD style = focus ? static_cast<DWORD>(GetWindowLongPtrW(focus, GWL_STYLE)) : 0;
                if (!(style & ES_MULTILINE)) {
                    HWND def_btn = GetDlgItem(dlg, IDOK);
                    if (def_btn && IsWindowEnabled(def_btn)) {
                        SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), reinterpret_cast<LPARAM>(def_btn));
                        continue;
                    }
                }
            }
        }
        if (IsDialogMessageW(dlg, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (owner && IsWindow(owner)) {
        EnableWindow(owner, TRUE);
        SetActiveWindow(owner);
    }
    if (IsWindow(dlg)) {
        DestroyWindow(dlg);
    }
}

static int CALLBACK browse_cb(HWND hwnd, UINT uMsg, LPARAM, LPARAM lpData) {
    if (uMsg == BFFM_INITIALIZED && lpData) {
        SendMessageW(hwnd, BFFM_SETSELECTIONW, TRUE, lpData);
    }
    return 0;
}

std::string browse_for_folder_utf8(HWND owner, const std::string& title, const std::string& initial_dir) {
    BROWSEINFOW bi{};
    std::wstring wtitle = utf8_to_wide(title);
    std::wstring winit = utf8_to_wide(initial_dir);
    bi.hwndOwner = owner;
    bi.lpszTitle = wtitle.c_str();
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
    bi.lpfn = browse_cb;
    bi.lParam = reinterpret_cast<LPARAM>(winit.empty() ? nullptr : winit.c_str());

    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return {};
    wchar_t path[MAX_PATH * 2]{};
    std::string out;
    if (SHGetPathFromIDListW(pidl, path)) {
        out = wide_to_utf8(path);
    }
    CoTaskMemFree(pidl);
    return out;
}

std::string open_file_dialog_utf8(HWND owner, const wchar_t* filter, const std::string& title) {
    wchar_t file_buf[MAX_PATH * 2]{};
    std::wstring wtitle = utf8_to_wide(title);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.lpstrTitle = wtitle.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        return wide_to_utf8(file_buf);
    }
    return {};
}

std::string save_file_dialog_utf8(HWND owner, const wchar_t* filter, const std::string& default_name, const std::string& title) {
    wchar_t file_buf[MAX_PATH * 2]{};
    std::wstring wdef = utf8_to_wide(default_name);
    wcsncpy_s(file_buf, wdef.c_str(), _TRUNCATE);
    std::wstring wtitle = utf8_to_wide(title);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.lpstrTitle = wtitle.c_str();
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&ofn)) {
        return wide_to_utf8(file_buf);
    }
    return {};
}

void copy_text_to_clipboard(HWND owner, const std::string& text) {
    std::wstring w = utf8_to_wide(text);
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
    if (hg) {
        void* p = GlobalLock(hg);
        if (p) {
            memcpy(p, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(hg);
            SetClipboardData(CF_UNICODETEXT, hg);
        } else {
            GlobalFree(hg);
        }
    }
    CloseClipboard();
}

std::string read_clipboard_text_utf8(HWND owner) {
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return {};
    if (!OpenClipboard(owner)) return {};
    std::string out;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h));
        if (p) {
            out = wide_to_utf8(p);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return out;
}

} // namespace opendm::ui
