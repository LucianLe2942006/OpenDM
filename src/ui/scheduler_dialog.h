#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../engine/download_manager.h"

namespace opendm::ui {

void show_scheduler_dialog(HWND owner, DownloadManager& mgr);

} // namespace opendm::ui
