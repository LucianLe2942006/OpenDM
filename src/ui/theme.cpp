#include "theme.h"
#include "ui_helpers.h"
#include "../common/utf8.h"

#include <commctrl.h>
#include <uxtheme.h>
#include <algorithm>
#include <mutex>

namespace opendm::ui {

namespace {

struct DwmMargins {
    int cxLeftWidth;
    int cxRightWidth;
    int cyTopHeight;
    int cyBottomHeight;
};

typedef LONG (WINAPI* PFN_RtlGetVersion)(OSVERSIONINFOW*);
typedef HRESULT (WINAPI* PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
typedef HRESULT (WINAPI* PFN_DwmIsCompositionEnabled)(BOOL*);
typedef HRESULT (WINAPI* PFN_DwmExtendFrameIntoClientArea)(HWND, const DwmMargins*);
typedef int (WINAPI* PFN_SetPreferredAppMode)(int);
typedef void (WINAPI* PFN_FlushMenuThemes)(void);

#ifndef WM_UAHDESTROYWINDOW
#define WM_UAHDESTROYWINDOW    0x0090
#endif
#ifndef WM_UAHDRAWMENU
#define WM_UAHDRAWMENU         0x0091
#endif
#ifndef WM_UAHDRAWMENUITEM
#define WM_UAHDRAWMENUITEM     0x0092
#endif
#ifndef WM_UAHINITMENU
#define WM_UAHINITMENU         0x0093
#endif
#ifndef WM_UAHMEASUREMENUITEM
#define WM_UAHMEASUREMENUITEM  0x0094
#endif
#ifndef WM_UAHNCPAINTMENUPOPUP
#define WM_UAHNCPAINTMENUPOPUP 0x0095
#endif

struct UAHMENU {
    HMENU hmenu;
    HDC hdc;
    DWORD dwFlags;
};

struct UAHMENUITEMMETRICS {
    struct { DWORD cx; DWORD cy; } rgsizeBar[2];
    struct { DWORD cx; DWORD cy; } rgsizePopup[4];
};

struct UAHMENUPOPUPMETRICS {
    DWORD rgcx[4];
    DWORD fUpdateMaxWidths : 2;
};

struct UAHMENUITEM {
    int iPosition;
    UAHMENUITEMMETRICS umim;
    UAHMENUPOPUPMETRICS umpm;
};

struct UAHDRAWMENUITEM {
    DRAWITEMSTRUCT dis;
    UAHMENU um;
    UAHMENUITEM umi;
};

static HMODULE g_dwm_mod = nullptr;
static PFN_DwmSetWindowAttribute g_pDwmSetWindowAttribute = nullptr;
static PFN_DwmIsCompositionEnabled g_pDwmIsCompositionEnabled = nullptr;
static PFN_DwmExtendFrameIntoClientArea g_pDwmExtendFrameIntoClientArea = nullptr;
static PFN_SetPreferredAppMode g_pSetPreferredAppMode = nullptr;
static PFN_FlushMenuThemes g_pFlushMenuThemes = nullptr;
static std::once_flag g_dwm_once;

static void init_dwm_procs() {
    std::call_once(g_dwm_once, []() {
        g_dwm_mod = LoadLibraryW(L"dwmapi.dll");
        if (g_dwm_mod) {
            g_pDwmSetWindowAttribute = reinterpret_cast<PFN_DwmSetWindowAttribute>(
                reinterpret_cast<void*>(GetProcAddress(g_dwm_mod, "DwmSetWindowAttribute")));
            g_pDwmIsCompositionEnabled = reinterpret_cast<PFN_DwmIsCompositionEnabled>(
                reinterpret_cast<void*>(GetProcAddress(g_dwm_mod, "DwmIsCompositionEnabled")));
            g_pDwmExtendFrameIntoClientArea = reinterpret_cast<PFN_DwmExtendFrameIntoClientArea>(
                reinterpret_cast<void*>(GetProcAddress(g_dwm_mod, "DwmExtendFrameIntoClientArea")));
        }
        HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
        if (ux) {
            g_pSetPreferredAppMode = reinterpret_cast<PFN_SetPreferredAppMode>(
                reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(135))));
            g_pFlushMenuThemes = reinterpret_cast<PFN_FlushMenuThemes>(
                reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(136))));
        }
    });
}

static ThemePalette make_light_palette(bool glass) {
    ThemePalette p{};
    p.dark = false;
    p.liquid_glass = glass;
    p.window_bg = RGB(240, 244, 248);
    p.surface_bg = RGB(255, 255, 255);
    p.surface_alt_bg = RGB(246, 249, 253);
    p.toolbar_bg_top = RGB(250, 252, 255);
    p.toolbar_bg = RGB(238, 244, 251);
    p.toolbar_bg_bot = RGB(224, 234, 246);
    p.toolbar_border = RGB(194, 210, 228);
    p.toolbar_hover_bg = RGB(224, 239, 255);
    p.toolbar_hover_border = RGB(122, 178, 234);
    p.toolbar_active_bg = RGB(198, 225, 252);
    p.glass_rim = RGB(255, 255, 255);
    p.header_bg = RGB(241, 245, 250);
    p.header_border = RGB(204, 216, 230);
    p.text = RGB(20, 28, 38);
    p.text_muted = RGB(88, 102, 118);
    p.accent = RGB(27, 110, 194);
    p.accent_soft = RGB(207, 232, 255);
    p.border = RGB(198, 210, 224);
    p.splitter = RGB(202, 214, 228);
    p.status_bg = RGB(238, 243, 249);
    p.status_text = RGB(30, 42, 56);
    p.progress_fill = RGB(27, 110, 194);
    p.progress_paused = RGB(217, 119, 6);
    p.progress_error = RGB(217, 48, 37);
    p.seg_track = RGB(231, 238, 246);
    p.seg_border = RGB(176, 194, 214);
    p.input_bg = RGB(255, 255, 255);
    p.input_text = RGB(20, 28, 38);
    p.status_complete = RGB(21, 128, 61);
    p.status_downloading = RGB(20, 96, 178);
    p.status_paused = RGB(180, 83, 9);
    p.status_error = RGB(217, 48, 37);
    p.status_downloading_ink = RGB(12, 68, 134);
    p.status_paused_bg = RGB(254, 243, 199);
    p.status_paused_ink = RGB(146, 64, 14);
    p.seg_active_hi = RGB(66, 165, 245);
    p.seg_active_lo = RGB(21, 101, 192);
    p.seg_done_hi = RGB(74, 222, 128);
    p.seg_done_lo = RGB(22, 163, 74);
    p.glass_capsule_top = RGB(37, 128, 218);
    p.glass_capsule_bot = RGB(16, 82, 156);
    p.glass_capsule_flat = RGB(27, 110, 194);
    p.dwm_border_glass = RGB(148, 192, 238);
    p.br_window = CreateSolidBrush(p.window_bg);
    p.br_surface = CreateSolidBrush(p.surface_bg);
    p.br_input = CreateSolidBrush(p.input_bg);
    p.br_toolbar = CreateSolidBrush(p.toolbar_bg);
    return p;
}

static ThemePalette make_dark_palette(bool glass) {
    ThemePalette p{};
    p.dark = true;
    p.liquid_glass = glass;
    p.window_bg = RGB(30, 32, 36);
    p.surface_bg = RGB(24, 26, 29);
    p.surface_alt_bg = RGB(30, 33, 37);
    p.toolbar_bg_top = RGB(44, 47, 52);
    p.toolbar_bg = RGB(37, 40, 45);
    p.toolbar_bg_bot = RGB(32, 35, 39);
    p.toolbar_border = RGB(58, 63, 70);
    p.toolbar_hover_bg = RGB(48, 66, 88);
    p.toolbar_hover_border = RGB(84, 148, 218);
    p.toolbar_active_bg = RGB(42, 78, 118);
    p.glass_rim = RGB(96, 165, 250);
    p.header_bg = RGB(38, 41, 46);
    p.header_border = RGB(58, 63, 70);
    p.text = RGB(232, 237, 243);
    p.text_muted = RGB(148, 160, 175);
    p.accent = RGB(77, 163, 255);
    p.accent_soft = RGB(28, 58, 92);
    p.border = RGB(56, 61, 69);
    p.splitter = RGB(48, 52, 59);
    p.status_bg = RGB(32, 35, 39);
    p.status_text = RGB(204, 213, 224);
    p.progress_fill = RGB(59, 130, 246);
    p.progress_paused = RGB(245, 158, 11);
    p.progress_error = RGB(248, 113, 113);
    p.seg_track = RGB(38, 43, 50);
    p.seg_border = RGB(66, 75, 88);
    p.input_bg = RGB(34, 37, 42);
    p.input_text = RGB(232, 237, 243);
    p.status_complete = RGB(74, 222, 128);
    p.status_downloading = RGB(96, 175, 255);
    p.status_paused = RGB(251, 191, 36);
    p.status_error = RGB(248, 113, 113);
    p.status_downloading_ink = RGB(147, 204, 255);
    p.status_paused_bg = RGB(74, 52, 18);
    p.status_paused_ink = RGB(252, 211, 77);
    p.seg_active_hi = RGB(86, 178, 255);
    p.seg_active_lo = RGB(29, 118, 214);
    p.seg_done_hi = RGB(74, 222, 128);
    p.seg_done_lo = RGB(22, 163, 74);
    p.glass_capsule_top = RGB(30, 102, 176);
    p.glass_capsule_bot = RGB(18, 62, 114);
    p.glass_capsule_flat = RGB(25, 88, 154);
    p.dwm_border_glass = RGB(72, 134, 202);
    p.br_window = CreateSolidBrush(p.window_bg);
    p.br_surface = CreateSolidBrush(p.surface_bg);
    p.br_input = CreateSolidBrush(p.input_bg);
    p.br_toolbar = CreateSolidBrush(p.toolbar_bg);
    return p;
}

static ThemePalette& light_storage(bool glass) {
    static ThemePalette s_light = make_light_palette(false);
    s_light.liquid_glass = glass;
    return s_light;
}

static ThemePalette& dark_storage(bool glass) {
    static ThemePalette s_dark = make_dark_palette(false);
    s_dark.liquid_glass = glass;
    return s_dark;
}

static const ThemePalette* g_active_palette = &light_storage(false);

static int blend_chan(int a, int b, int num, int den) {
    return a + (b - a) * num / den;
}

static COLORREF blend_color(COLORREF a, COLORREF b, int num, int den) {
    return RGB(
        blend_chan(GetRValue(a), GetRValue(b), num, den),
        blend_chan(GetGValue(a), GetGValue(b), num, den),
        blend_chan(GetBValue(a), GetBValue(b), num, den)
    );
}

static LRESULT CALLBACK dark_tab_subclass_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                              UINT_PTR uid, DWORD_PTR) {
    const auto& th = active_theme();
    if (th.dark) {
        if (msg == WM_ERASEBKGND) {
            return 1;
        }
        if (msg == WM_PAINT) {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);

            // Double-buffer tab header + body for flicker-free dark rendering
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, std::max<int>(1, rc.right), std::max<int>(1, rc.bottom));
            HGDIOBJ old_bmp = SelectObject(mem, bmp);

            FillRect(mem, &rc, th.br_window);

            RECT page_rc = rc;
            TabCtrl_AdjustRect(hwnd, FALSE, &page_rc);
            RECT body_rc{rc.left, std::max<int>(rc.top, page_rc.top - scale_dpi(hwnd, 4)), rc.right, rc.bottom};
            FillRect(mem, &body_rc, th.br_surface);
            HPEN bpen = CreatePen(PS_SOLID, 1, th.border);
            HGDIOBJ old_pen = SelectObject(mem, bpen);
            HGDIOBJ old_br = SelectObject(mem, GetStockObject(NULL_BRUSH));
            Rectangle(mem, body_rc.left, body_rc.top, body_rc.right, body_rc.bottom);

            int sel = TabCtrl_GetCurSel(hwnd);
            int count = TabCtrl_GetItemCount(hwnd);
            HGDIOBJ old_font = SelectObject(mem, get_ui_font(hwnd));
            SetBkMode(mem, OPAQUE);

            for (int i = 0; i < count; ++i) {
                RECT tr{};
                if (!TabCtrl_GetItemRect(hwnd, i, &tr)) continue;
                bool active = (i == sel);
                if (active) {
                    tr.top = std::max<int>(rc.top, tr.top - 1);
                    tr.bottom = body_rc.top + 1;
                }
                COLORREF bg = active ? th.surface_bg : th.toolbar_bg;
                HBRUSH tbr = CreateSolidBrush(bg);
                SelectObject(mem, tbr);
                HPEN tpen = CreatePen(PS_SOLID, 1, active ? th.accent : th.border);
                SelectObject(mem, tpen);
                int r = scale_dpi(hwnd, 5);
                RoundRect(mem, tr.left + 1, tr.top + 1, tr.right - 1, tr.bottom + r, r, r);
                if (active) {
                    RECT cover{tr.left + 2, body_rc.top - 1, tr.right - 2, body_rc.top + 3};
                    FillRect(mem, &cover, th.br_surface);
                    HPEN apen = CreatePen(PS_SOLID, scale_dpi(hwnd, 2), th.accent);
                    SelectObject(mem, apen);
                    MoveToEx(mem, tr.left + scale_dpi(hwnd, 6), tr.top + scale_dpi(hwnd, 3), nullptr);
                    LineTo(mem, tr.right - scale_dpi(hwnd, 6), tr.top + scale_dpi(hwnd, 3));
                    SelectObject(mem, tpen);
                    DeleteObject(apen);
                }

                wchar_t buf[128]{};
                TCITEMW ti{};
                ti.mask = TCIF_TEXT;
                ti.pszText = buf;
                ti.cchTextMax = 127;
                if (TabCtrl_GetItem(hwnd, i, &ti)) {
                    SetBkColor(mem, bg);
                    SetTextColor(mem, active ? th.text : th.text_muted);
                    RECT txt_rc{tr.left + 2, tr.top + 3, tr.right - 2, tr.bottom - 1};
                    DrawTextW(mem, buf, -1, &txt_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                }
                SelectObject(mem, old_br);
                SelectObject(mem, old_pen);
                DeleteObject(tbr);
                DeleteObject(tpen);
            }

            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old_font);
            SelectObject(mem, old_pen);
            SelectObject(mem, old_br);
            DeleteObject(bpen);
            SelectObject(mem, old_bmp);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, dark_tab_subclass_proc, uid);
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK dark_lv_header_subclass_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                                     UINT_PTR uid, DWORD_PTR) {
    const auto& th = active_theme();
    if (msg == WM_NOTIFY && th.dark) {
        auto* hdr = reinterpret_cast<NMHDR*>(lp);
        HWND lv_hdr = ListView_GetHeader(hwnd);
        if (hdr && lv_hdr && hdr->hwndFrom == lv_hdr && hdr->code == NM_CUSTOMDRAW) {
            auto* cd = reinterpret_cast<NMCUSTOMDRAW*>(lp);
            if (cd->dwDrawStage == CDDS_PREPAINT) {
                return CDRF_NOTIFYITEMDRAW;
            }
            if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
                SetBkColor(cd->hdc, th.header_bg);
                ExtTextOutW(cd->hdc, 0, 0, ETO_OPAQUE, &cd->rc, nullptr, 0, nullptr);
                HPEN pen = CreatePen(PS_SOLID, 1, th.header_border);
                HGDIOBJ op = SelectObject(cd->hdc, pen);
                MoveToEx(cd->hdc, cd->rc.right - 1, cd->rc.top + 3, nullptr);
                LineTo(cd->hdc, cd->rc.right - 1, cd->rc.bottom - 3);
                MoveToEx(cd->hdc, cd->rc.left, cd->rc.bottom - 1, nullptr);
                LineTo(cd->hdc, cd->rc.right, cd->rc.bottom - 1);
                SelectObject(cd->hdc, op);
                DeleteObject(pen);

                wchar_t buf[128]{};
                HDITEMW hdi{};
                hdi.mask = HDI_TEXT | HDI_FORMAT;
                hdi.pszText = buf;
                hdi.cchTextMax = 127;
                if (Header_GetItem(lv_hdr, static_cast<int>(cd->dwItemSpec), &hdi)) {
                    RECT trc = cd->rc;
                    trc.left += scale_dpi(hwnd, 6);
                    trc.right -= scale_dpi(hwnd, 6);
                    UINT fmt = DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX;
                    if (hdi.fmt & HDF_RIGHT) fmt |= DT_RIGHT;
                    else if (hdi.fmt & HDF_CENTER) fmt |= DT_CENTER;
                    else fmt |= DT_LEFT;
                    HFONT of = static_cast<HFONT>(SelectObject(cd->hdc, get_ui_font(hwnd)));
                    SetBkMode(cd->hdc, OPAQUE);
                    SetBkColor(cd->hdc, th.header_bg);
                    SetTextColor(cd->hdc, th.text);
                    DrawTextW(cd->hdc, buf, -1, &trc, fmt);
                    SelectObject(cd->hdc, of);
                }
                return CDRF_SKIPDEFAULT;
            }
        }
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, dark_lv_header_subclass_proc, uid);
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

} // namespace

int get_windows_build_number() {
    static int s_build = -1;
    if (s_build >= 0) return s_build;
    s_build = 7601;
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        auto rtl = reinterpret_cast<PFN_RtlGetVersion>(
            reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")));
        if (rtl) {
            OSVERSIONINFOW ovi{};
            ovi.dwOSVersionInfoSize = sizeof(ovi);
            if (rtl(&ovi) == 0) {
                s_build = static_cast<int>(ovi.dwBuildNumber);
            }
        }
    }
    return s_build;
}

bool is_windows_dark_mode_enabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &key) == ERROR_SUCCESS) {
        DWORD val = 1;
        DWORD size = sizeof(val);
        DWORD type = 0;
        LSTATUS st = RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, &type,
                                      reinterpret_cast<LPBYTE>(&val), &size);
        RegCloseKey(key);
        if (st == ERROR_SUCCESS && type == REG_DWORD) {
            return val == 0;
        }
    }
    return false;
}

bool is_liquid_glass_supported() {
    if (get_windows_build_number() < 17763) return false;
    init_dwm_procs();
    if (!g_pDwmSetWindowAttribute || !g_pDwmIsCompositionEnabled) return false;
    BOOL enabled = FALSE;
    if (FAILED(g_pDwmIsCompositionEnabled(&enabled))) return false;
    return enabled != FALSE;
}

void set_active_theme(ThemeMode mode, bool liquid_glass_pref) {
    bool dark = false;
    if (mode == ThemeMode::Dark) {
        dark = true;
    } else if (mode == ThemeMode::Light) {
        dark = false;
    } else {
        dark = is_windows_dark_mode_enabled();
    }
    bool glass = liquid_glass_pref && is_liquid_glass_supported();
    g_active_palette = dark ? &dark_storage(glass) : &light_storage(glass);

    if (get_windows_build_number() >= 18362) {
        init_dwm_procs();
        if (g_pSetPreferredAppMode) {
            // 2 = ForceDark, 3 = ForceLight on Win10 1903+ / Win11
            g_pSetPreferredAppMode(dark ? 2 : 3);
        }
        if (g_pFlushMenuThemes) {
            g_pFlushMenuThemes();
        }
    }
}

const ThemePalette& active_theme() {
    return *g_active_palette;
}

void apply_window_theme(HWND hwnd, bool allow_backdrop) {
    if (!hwnd || !IsWindow(hwnd)) return;
    init_dwm_procs();
    if (!g_pDwmSetWindowAttribute) return;

    const auto& th = active_theme();
    int build = get_windows_build_number();
    BOOL dark_val = th.dark ? TRUE : FALSE;

    // Dark title bar: attr 20 on Win10 2004+ / Win11, fallback attr 19 on Win10 1809..1909
    if (build >= 19041) {
        g_pDwmSetWindowAttribute(hwnd, 20, &dark_val, sizeof(dark_val));
    } else if (build >= 17763) {
        g_pDwmSetWindowAttribute(hwnd, 19, &dark_val, sizeof(dark_val));
    }

    // Win11 rounded corners + frosted backdrop + luminous rim
    if (build >= 22000) {
        DWORD corner = 2; // DWMWCP_ROUND
        g_pDwmSetWindowAttribute(hwnd, 33, &corner, sizeof(corner));

        COLORREF border_col = th.liquid_glass
            ? th.dwm_border_glass
            : static_cast<COLORREF>(0xFFFFFFFFu); // DWMWA_COLOR_DEFAULT
        g_pDwmSetWindowAttribute(hwnd, 34, &border_col, sizeof(border_col));

        if (allow_backdrop && build >= 22621) {
            // DWMSBT_TRANSIENTWINDOW (Acrylic) = 3 when glass active, DWMSBT_AUTO = 0 otherwise
            DWORD backdrop = th.liquid_glass ? 3u : 0u;
            g_pDwmSetWindowAttribute(hwnd, 38, &backdrop, sizeof(backdrop));
        }
    }
}

void apply_control_theme(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    const auto& th = active_theme();

    wchar_t cls[64]{};
    GetClassNameW(hwnd, cls, 63);
    DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));

    if (_wcsicmp(cls, L"Button") == 0) {
        DWORD btype = style & BS_TYPEMASK;
        if (btype == BS_PUSHBUTTON || btype == BS_DEFPUSHBUTTON) {
            SetWindowTheme(hwnd, th.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        } else {
            // Checkboxes, radios, groupboxes: un-theme in dark mode so WM_CTLCOLORSTATIC draws light text
            SetWindowTheme(hwnd, th.dark ? L"" : L"Explorer", th.dark ? L"" : nullptr);
        }
    } else if (_wcsicmp(cls, L"ComboBox") == 0) {
        SetWindowTheme(hwnd, th.dark ? L"DarkMode_CFD" : L"Explorer", nullptr);
    } else if (_wcsicmp(cls, L"Edit") == 0 || _wcsicmp(cls, L"ListBox") == 0) {
        SetWindowTheme(hwnd, th.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    } else if (_wcsicmp(cls, PROGRESS_CLASSW) == 0) {
        if (th.dark) {
            SetWindowTheme(hwnd, L"", L"");
            SendMessageW(hwnd, PBM_SETBKCOLOR, 0, static_cast<LPARAM>(th.seg_track));
            SendMessageW(hwnd, PBM_SETBARCOLOR, 0, static_cast<LPARAM>(th.progress_fill));
        } else {
            SetWindowTheme(hwnd, L"Explorer", nullptr);
        }
    } else if (_wcsicmp(cls, WC_LISTVIEWW) == 0) {
        SetWindowTheme(hwnd, th.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        ListView_SetBkColor(hwnd, th.surface_bg);
        ListView_SetTextBkColor(hwnd, th.surface_bg);
        ListView_SetTextColor(hwnd, th.text);
        HWND hdr = ListView_GetHeader(hwnd);
        if (hdr) {
            SetWindowTheme(hdr, th.dark ? L"DarkMode_ItemsView" : L"Explorer", nullptr);
            InvalidateRect(hdr, nullptr, TRUE);
        }
        SetWindowSubclass(hwnd, dark_lv_header_subclass_proc, 203, 0);
    } else if (_wcsicmp(cls, WC_TREEVIEWW) == 0) {
        SetWindowTheme(hwnd, th.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        TreeView_SetBkColor(hwnd, th.surface_bg);
        TreeView_SetTextColor(hwnd, th.text);
        TreeView_SetLineColor(hwnd, th.border);
    } else if (_wcsicmp(cls, WC_TABCONTROLW) == 0) {
        subclass_dark_tab_control(hwnd);
    }
    InvalidateRect(hwnd, nullptr, TRUE);
}

static BOOL CALLBACK enum_apply_child_proc(HWND hwnd, LPARAM) {
    apply_control_theme(hwnd);
    return TRUE;
}

void apply_dialog_controls_theme(HWND dlg) {
    if (!dlg || !IsWindow(dlg)) return;
    EnumChildWindows(dlg, enum_apply_child_proc, 0);
}

void subclass_dark_tab_control(HWND tab_ctrl) {
    if (!tab_ctrl || !IsWindow(tab_ctrl)) return;
    SetWindowSubclass(tab_ctrl, dark_tab_subclass_proc, 202, 0);
}

void paint_toolbar_glass_backdrop(HDC hdc, const RECT& rc) {
    const auto& th = active_theme();
    int h = std::max<int>(1, rc.bottom - rc.top);
    if (th.liquid_glass) {
        COLORREF top = blend_color(th.toolbar_bg, th.glass_rim, th.dark ? 12 : 35, 100);
        COLORREF bot = th.toolbar_bg;
        int fill_h = std::max<int>(1, h - 1);
        for (int y = rc.top; y < rc.bottom - 1; ++y) {
            int dy = y - rc.top;
            COLORREF row_col = blend_color(top, bot, dy, fill_h);
            SetBkColor(hdc, row_col);
            RECT strip{rc.left, y, rc.right, y + 1};
            ExtTextOutW(hdc, 0, 0, ETO_OPAQUE, &strip, nullptr, 0, nullptr);
        }

        // Top specular rim + bottom hairline separator
        HPEN rim = CreatePen(PS_SOLID, 1, blend_color(th.toolbar_bg, th.glass_rim, th.dark ? 45 : 85, 100));
        HPEN bdr = CreatePen(PS_SOLID, 1, th.toolbar_border);
        HGDIOBJ old_pen = SelectObject(hdc, rim);
        MoveToEx(hdc, rc.left, rc.top, nullptr);
        LineTo(hdc, rc.right, rc.top);
        SelectObject(hdc, bdr);
        MoveToEx(hdc, rc.left, rc.bottom - 1, nullptr);
        LineTo(hdc, rc.right, rc.bottom - 1);
        SelectObject(hdc, old_pen);
        DeleteObject(rim);
        DeleteObject(bdr);
    } else {
        RECT fill = rc;
        if (h > 1) fill.bottom -= 1;
        FillRect(hdc, &fill, th.br_toolbar);
        HPEN bdr = CreatePen(PS_SOLID, 1, th.toolbar_border);
        HGDIOBJ old_pen = SelectObject(hdc, bdr);
        MoveToEx(hdc, rc.left, rc.bottom - 1, nullptr);
        LineTo(hdc, rc.right, rc.bottom - 1);
        SelectObject(hdc, old_pen);
        DeleteObject(bdr);
    }
}

void set_window_glass_margins(HWND hwnd, int left, int top, int right, int bottom) {
    if (!hwnd || !IsWindow(hwnd)) return;
    init_dwm_procs();
    if (!g_pDwmExtendFrameIntoClientArea) return;
    DwmMargins m{left, right, top, bottom};
    g_pDwmExtendFrameIntoClientArea(hwnd, &m);
}

void draw_glass_text(HDC dib_dc, void* dib_bits, int dib_w, int dib_h,
                     HWND hwnd, HFONT font, const std::wstring& text,
                     RECT rc, COLORREF color, UINT dt_flags) {
    if (!dib_dc || text.empty()) return;
    HTHEME hTheme = OpenThemeData(hwnd, L"CompositedWindow::Window");
    if (!hTheme) hTheme = OpenThemeData(hwnd, L"Window");

    if (hTheme) {
        HGDIOBJ old_f = SelectObject(dib_dc, font);
        DTTOPTS opts{};
        opts.dwSize = sizeof(opts);
        opts.dwFlags = DTT_COMPOSITED | DTT_TEXTCOLOR;
        opts.crText = color;
        HRESULT hr = DrawThemeTextEx(hTheme, dib_dc, 0, 0, text.c_str(), -1, dt_flags, &rc, &opts);
        SelectObject(dib_dc, old_f);
        CloseThemeData(hTheme);
        if (SUCCEEDED(hr)) return;
    }

    if (!dib_bits || dib_w <= 0 || dib_h <= 0) return;
    int mw = std::max<int>(1, rc.right - rc.left);
    int mh = std::max<int>(1, rc.bottom - rc.top);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = mw;
    bmi.bmiHeader.biHeight = -mh;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* mask_bits = nullptr;
    HDC mask_dc = CreateCompatibleDC(dib_dc);
    HBITMAP mask_bmp = CreateDIBSection(dib_dc, &bmi, DIB_RGB_COLORS, &mask_bits, nullptr, 0);
    if (mask_bmp && mask_bits) {
        HGDIOBJ omb = SelectObject(mask_dc, mask_bmp);
        RECT mrc{0, 0, mw, mh};
        HBRUSH blk = CreateSolidBrush(RGB(0, 0, 0));
        FillRect(mask_dc, &mrc, blk);
        DeleteObject(blk);
        HGDIOBJ omf = SelectObject(mask_dc, font);
        SetBkMode(mask_dc, TRANSPARENT);
        SetTextColor(mask_dc, RGB(255, 255, 255));
        DrawTextW(mask_dc, text.c_str(), -1, &mrc, dt_flags);
        SelectObject(mask_dc, omf);

        auto* dst = static_cast<uint8_t*>(dib_bits);
        auto* msk = static_cast<const uint8_t*>(mask_bits);
        int ir = GetRValue(color), ig = GetGValue(color), ib = GetBValue(color);
        for (int y = 0; y < mh; ++y) {
            int dy = rc.top + y;
            if (dy < 0 || dy >= dib_h) continue;
            for (int x = 0; x < mw; ++x) {
                int dx = rc.left + x;
                if (dx < 0 || dx >= dib_w) continue;
                size_t si = (static_cast<size_t>(y) * mw + x) * 4;
                int cov = std::max({msk[si + 0], msk[si + 1], msk[si + 2]});
                if (cov == 0) continue;
                size_t di = (static_cast<size_t>(dy) * dib_w + dx) * 4;
                int inv = 255 - cov;
                dst[di + 0] = static_cast<uint8_t>(std::min(255, (ib * cov + dst[di + 0] * inv) / 255));
                dst[di + 1] = static_cast<uint8_t>(std::min(255, (ig * cov + dst[di + 1] * inv) / 255));
                dst[di + 2] = static_cast<uint8_t>(std::min(255, (ir * cov + dst[di + 2] * inv) / 255));
                dst[di + 3] = static_cast<uint8_t>(std::min(255, cov + (dst[di + 3] * inv) / 255));
            }
        }
        SelectObject(mask_dc, omb);
        DeleteObject(mask_bmp);
    }
    DeleteDC(mask_dc);
}

LRESULT handle_themed_ctlcolor(UINT msg, HDC hdc, HWND ctrl, HWND tab_ctrl, COLORREF override_text) {
    const auto& th = active_theme();
    if (msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) {
        SetBkMode(hdc, OPAQUE);
        SetTextColor(hdc, override_text != CLR_INVALID ? override_text : th.input_text);
        SetBkColor(hdc, th.input_bg);
        return reinterpret_cast<LRESULT>(th.br_input);
    }

    if (tab_ctrl && IsWindow(tab_ctrl) && ctrl) {
        RECT trc{}, crc{};
        GetWindowRect(tab_ctrl, &trc);
        TabCtrl_AdjustRect(tab_ctrl, FALSE, &trc);
        GetWindowRect(ctrl, &crc);
        POINT pt{(crc.left + crc.right) / 2, (crc.top + crc.bottom) / 2};
        if (PtInRect(&trc, pt)) {
            SetBkMode(hdc, OPAQUE);
            SetBkColor(hdc, th.surface_bg);
            SetTextColor(hdc, override_text != CLR_INVALID ? override_text : th.text);
            return reinterpret_cast<LRESULT>(th.br_surface);
        }
    }

    SetBkMode(hdc, OPAQUE);
    SetBkColor(hdc, th.window_bg);
    SetTextColor(hdc, override_text != CLR_INVALID ? override_text : th.text);
    return reinterpret_cast<LRESULT>(th.br_window);
}

bool handle_themed_erase_bkgnd(HWND hwnd, HDC hdc, bool use_surface_bg) {
    if (!hwnd || !hdc) return false;
    const auto& th = active_theme();
    RECT rc{};
    GetClientRect(hwnd, &rc);
    FillRect(hdc, &rc, use_surface_bg ? th.br_surface : th.br_window);
    return true;
}

static void draw_dark_menubar_line(HWND hwnd) {
    const auto& th = active_theme();
    if (!th.dark || !GetMenu(hwnd)) return;
    MENUBARINFO mbi{};
    mbi.cbSize = sizeof(mbi);
    if (!GetMenuBarInfo(hwnd, OBJID_MENU, 0, &mbi)) return;
    RECT wr{};
    GetWindowRect(hwnd, &wr);
    RECT line = mbi.rcBar;
    OffsetRect(&line, -wr.left, -wr.top);
    line.top = line.bottom;
    line.bottom += 1;
    HDC hdc = GetWindowDC(hwnd);
    if (hdc) {
        HBRUSH br = CreateSolidBrush(th.toolbar_bg);
        FillRect(hdc, &line, br);
        DeleteObject(br);
        ReleaseDC(hwnd, hdc);
    }
}

bool handle_dark_menubar_msg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT& out_res) {
    const auto& th = active_theme();
    if (!th.dark) return false;

    switch (msg) {
        case WM_UAHDRAWMENU: {
            auto* pudm = reinterpret_cast<UAHMENU*>(lp);
            MENUBARINFO mbi{};
            mbi.cbSize = sizeof(mbi);
            if (pudm && GetMenuBarInfo(hwnd, OBJID_MENU, 0, &mbi)) {
                RECT wr{};
                GetWindowRect(hwnd, &wr);
                RECT rc = mbi.rcBar;
                OffsetRect(&rc, -wr.left, -wr.top);
                FillRect(pudm->hdc, &rc, th.br_toolbar);
            }
            out_res = 0;
            return true;
        }
        case WM_UAHDRAWMENUITEM: {
            auto* pudmi = reinterpret_cast<UAHDRAWMENUITEM*>(lp);
            if (!pudmi) break;

            wchar_t txt[128]{};
            MENUITEMINFOW mii{};
            mii.cbSize = sizeof(mii);
            mii.fMask = MIIM_STRING;
            mii.dwTypeData = txt;
            mii.cch = 127;
            GetMenuItemInfoW(pudmi->um.hmenu, pudmi->umi.iPosition, TRUE, &mii);

            UINT st = pudmi->dis.itemState;
            bool hot = (st & (ODS_HOTLIGHT | ODS_SELECTED)) != 0;
            bool disabled = (st & (ODS_DISABLED | ODS_GRAYED)) != 0;
            bool inactive = (st & ODS_INACTIVE) != 0;

            RECT rc = pudmi->dis.rcItem;
            HBRUSH bg = CreateSolidBrush(hot ? th.toolbar_hover_bg : th.toolbar_bg);
            FillRect(pudmi->um.hdc, &rc, bg);
            DeleteObject(bg);

            DWORD flags = DT_CENTER | DT_VCENTER | DT_SINGLELINE;
            if (st & ODS_NOACCEL) flags |= DT_HIDEPREFIX;

            HFONT old_f = static_cast<HFONT>(SelectObject(pudmi->um.hdc, get_ui_font(hwnd)));
            SetBkMode(pudmi->um.hdc, OPAQUE);
            SetBkColor(pudmi->um.hdc, hot ? th.toolbar_hover_bg : th.toolbar_bg);
            SetTextColor(pudmi->um.hdc, (disabled || inactive) ? th.text_muted : th.text);
            DrawTextW(pudmi->um.hdc, txt, -1, &rc, flags);
            SelectObject(pudmi->um.hdc, old_f);
            out_res = 0;
            return true;
        }
        case WM_NCPAINT:
        case WM_NCACTIVATE: {
            out_res = DefWindowProcW(hwnd, msg, wp, lp);
            draw_dark_menubar_line(hwnd);
            return true;
        }
    }
    return false;
}

} // namespace opendm::ui
