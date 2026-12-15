#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../common/types.h"
#include "../engine/download_manager.h"

namespace opendm::ui {

void show_properties_dialog(HWND owner, const DownloadItem& item);
void show_download_complete_dialog(HWND owner, const DownloadItem& item);

} // namespace opendm::ui
