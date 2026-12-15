#pragma once

#include "types.h"
#include <string>
#include <vector>

namespace opendm {

struct PersistedState {
    uint64_t next_download_id = 1;
    uint32_t next_queue_id = 3;
    AppSettings settings;
    std::vector<QueueConfig> queues;
    std::vector<DownloadItem> downloads;
};

AppSettings make_default_settings();
std::vector<QueueConfig> make_default_queues();

// Resolves default storage directory (portable data\ if portable.flag exists, else %APPDATA%\OpenDM)
std::wstring get_default_data_dir_w();
std::wstring get_exe_dir_w();

bool load_state_from_dir(const std::wstring& data_dir, PersistedState& out_state);
bool save_state_to_dir(const std::wstring& data_dir, const PersistedState& state);

} // namespace opendm
