#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <string>

namespace opendm::ui {

HFONT get_ui_font(HWND hwnd = nullptr);
HFONT get_ui_bold_font(HWND hwnd = nullptr);
HBRUSH get_white_brush();
int get_window_dpi(HWND hwnd);
int scale_dpi(HWND hwnd, int px);

void apply_explorer_theme(HWND hwnd);
void set_edit_cue_banner(HWND edit, const std::string& placeholder);

std::string get_window_text_utf8(HWND hwnd);
void set_window_text_utf8(HWND hwnd, const std::string& text);

HWND create_label(HWND parent, const std::string& text, int x, int y, int w, int h, int id = 0);
HWND create_label_ellipsis(HWND parent, const std::string& text, int x, int y, int w, int h, int id = 0);
HWND create_edit(HWND parent, const std::string& text, int x, int y, int w, int h, int id, DWORD extra_style = 0);
HWND create_button(HWND parent, const std::string& text, int x, int y, int w, int h, int id, bool is_default = false);
HWND create_checkbox(HWND parent, const std::string& text, int x, int y, int w, int h, int id, bool checked = false);
HWND create_groupbox(HWND parent, const std::string& text, int x, int y, int w, int h, int id = 0);
HWND create_combo(HWND parent, int x, int y, int w, int h, int id, bool dropdown_list = true);

// Creates a DPI-scaled, work-area-centered modal/popup window from exact client dimensions.
HWND create_dialog_window(HWND owner, const wchar_t* cls_name, const std::string& title,
                          int client_w_96, int client_h_96, DWORD style, DWORD ex_style, void* param);

// Handles WM_CTLCOLORSTATIC / WM_CTLCOLORBTN for controls placed inside a SysTabControl32 page
// so checkboxes and labels render cleanly on the white tab surface without gray stripes.
LRESULT handle_tab_child_ctlcolor(HDC hdc, HWND ctrl, HWND tab_ctrl, COLORREF text_color = CLR_INVALID);

// Runs a modal message loop until `done_flag` becomes true, then re-enables `owner`.
void run_modal_loop(HWND dlg, HWND owner, const bool& done_flag);

std::string browse_for_folder_utf8(HWND owner, const std::string& title, const std::string& initial_dir = "");
std::string open_file_dialog_utf8(HWND owner, const wchar_t* filter, const std::string& title);
std::string save_file_dialog_utf8(HWND owner, const wchar_t* filter, const std::string& default_name, const std::string& title);

void copy_text_to_clipboard(HWND owner, const std::string& text);
std::string read_clipboard_text_utf8(HWND owner);

} // namespace opendm::ui
