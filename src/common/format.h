#pragma once

#include "types.h"
#include <cstdint>
#include <string>
#include <vector>

namespace opendm {

std::string format_bytes(uint64_t bytes);
std::string format_speed(double bytes_per_sec);
std::string format_eta(int64_t seconds);
std::string format_timestamp(int64_t unix_sec);
int64_t current_unix_timestamp();

// Expands IDM-style batch wildcard patterns like:
//   https://example.com/file_[01-12].zip
//   https://example.com/part_[a-d].rar
std::vector<std::string> expand_batch_url(const std::string& pattern, size_t max_results = 2000);

struct ImportedUrlEntry {
    std::string url;
    std::string filename;
    std::string referer;
    std::string cookies;
    std::string user_agent;
    std::string description;
};

// Parses plain text URL lists (.txt) and IDM-style .ef2 files
std::vector<ImportedUrlEntry> parse_url_list_text(const std::string& text);
std::string export_downloads_to_ef2(const std::vector<DownloadItem>& items);
std::string export_downloads_to_txt(const std::vector<DownloadItem>& items);

} // namespace opendm
