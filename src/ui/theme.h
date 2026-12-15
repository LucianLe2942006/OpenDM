#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "../common/types.h"

namespace opendm::ui {

struct ThemePalette {
    bool dark = false;
    bool liquid_glass = false;

    COLORREF window_bg = 0;
    COLORREF surface_bg = 0;
    COLORREF surface_alt_bg = 0;
    COLORREF toolbar_bg = 0;
    COLORREF toolbar_bg_top = 0;
    COLORREF toolbar_bg_bot = 0;
    COLORREF toolbar_border = 0;
    COLORREF toolbar_hover_bg = 0;
    COLORREF toolbar_hover_border = 0;
    COLORREF toolbar_active_bg = 0;
    COLORREF glass_rim = 0;
    COLORREF header_bg = 0;
    COLORREF header_border = 0;
    COLORREF text = 0;
    COLORREF text_muted = 0;
    COLORREF accent = 0;
    COLORREF accent_soft = 0;
    COLORREF border = 0;
    COLORREF splitter = 0;
    COLORREF status_bg = 0;
    COLORREF status_text = 0;
    COLORREF progress_fill = 0;
    COLORREF progress_paused = 0;
    COLORREF progress_error = 0;
    COLORREF seg_track = 0;
    COLORREF seg_border = 0;
    COLORREF input_bg = 0;
    COLORREF input_text = 0;

    // Semantic status, segment bar, Liquid Glass capsule, and DWM accent colors
    COLORREF status_complete = 0;
    COLORREF status_downloading = 0;
    COLORREF status_paused = 0;
    COLORREF status_error = 0;
    COLORREF status_downloading_ink = 0;
    COLORREF status_paused_bg = 0;
    COLORREF status_paused_ink = 0;
    COLORREF seg_active_hi = 0;
    COLORREF seg_active_lo = 0;
    COLORREF seg_done_hi = 0;
    COLORREF seg_done_lo = 0;
    COLORREF glass_capsule_top = 0;
    COLORREF glass_capsule_bot = 0;
    COLORREF glass_capsule_flat = 0;
    COLORREF dwm_border_glass = 0;

    HBRUSH br_window = nullptr;
    HBRUSH br_surface = nullptr;
    HBRUSH br_input = nullptr;
    HBRUSH br_toolbar = nullptr;
};

bool is_windows_dark_mode_enabled();
bool is_liquid_glass_supported();
int get_windows_build_number();

void set_active_theme(ThemeMode mode, bool liquid_glass_pref);
const ThemePalette& active_theme();

void apply_window_theme(HWND hwnd, bool allow_backdrop = true);
void set_window_glass_margins(HWND hwnd, int left, int top, int right, int bottom);
void apply_control_theme(HWND hwnd);
void apply_dialog_controls_theme(HWND dlg);

void subclass_dark_tab_control(HWND tab_ctrl);
void paint_toolbar_glass_backdrop(HDC hdc, const RECT& rc);
void draw_glass_text(HDC dib_dc, void* dib_bits, int dib_w, int dib_h,
                     HWND hwnd, HFONT font, const std::wstring& text,
                     RECT rc, COLORREF color, UINT dt_flags);

LRESULT handle_themed_ctlcolor(UINT msg, HDC hdc, HWND ctrl, HWND tab_ctrl = nullptr, COLORREF override_text = CLR_INVALID);
bool handle_themed_erase_bkgnd(HWND hwnd, HDC hdc, bool use_surface_bg = true);
bool handle_dark_menubar_msg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT& out_res);

} // namespace opendm::ui
