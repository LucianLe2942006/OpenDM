#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <cstdint>
#include <string>
#include <vector>

namespace opendm::ui {

enum ToolbarIconIdx {
    TB_ICON_ADD = 0,
    TB_ICON_RESUME,
    TB_ICON_STOP,
    TB_ICON_STOP_ALL,
    TB_ICON_DELETE,
    TB_ICON_DELETE_COMPLETE,
    TB_ICON_OPTIONS,
    TB_ICON_SCHEDULER,
    TB_ICON_START_QUEUE,
    TB_ICON_STOP_QUEUE,
    TB_ICON_GRABBER,
    TB_ICON_SPEED_LIMIT,
    TB_ICON_COUNT
};

enum TreeIconIdx {
    TREE_ICON_ALL = 0,
    TREE_ICON_COMPRESSED,
    TREE_ICON_DOCUMENTS,
    TREE_ICON_MUSIC,
    TREE_ICON_PROGRAMS,
    TREE_ICON_VIDEO,
    TREE_ICON_FOLDER,
    TREE_ICON_UNFINISHED,
    TREE_ICON_FINISHED,
    TREE_ICON_QUEUE,
    TREE_ICON_COUNT
};

enum FileIconIdx {
    FILE_ICON_DEFAULT = 0,
    FILE_ICON_COMPRESSED,
    FILE_ICON_DOCUMENT,
    FILE_ICON_MUSIC,
    FILE_ICON_PROGRAM,
    FILE_ICON_VIDEO,
    FILE_ICON_COUNT
};

HIMAGELIST create_toolbar_imagelist(int icon_px = 32);
HIMAGELIST create_tree_imagelist(int icon_px = 16);
HIMAGELIST create_file_imagelist(int icon_px = 16);
HBITMAP create_file_icon_bitmap(int file_icon_idx, int icon_px);
void render_toolbar_icon_bgra(int idx, int icon_px, std::vector<uint8_t>& out_bgra);
int tree_icon_for_category(const std::string& category);
int file_icon_for_category_or_name(const std::string& category, const std::string& filename);

} // namespace opendm::ui
