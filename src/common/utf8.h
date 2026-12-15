#pragma once

#include "types.h"
#include <string>
#include <vector>

namespace opendm {

std::wstring utf8_to_wide(const std::string& s);
std::string wide_to_utf8(const std::wstring& ws);

std::string ascii_lower(std::string s);
std::string ascii_upper(std::string s);
std::string trim_ascii(const std::string& s);

std::string url_decode(const std::string& s);
std::string sanitize_filename(const std::string& name);

std::string extract_filename_from_url(const std::string& url);
std::string extract_filename_from_content_disposition(const std::string& header);
std::string get_file_extension_upper(const std::string& filename);

std::string guess_category_for_filename(const std::string& filename, const std::vector<CategoryRule>& rules);
std::string get_default_dir_for_category(const std::string& category, const AppSettings& settings);

std::wstring join_path_w(const std::wstring& dir, const std::wstring& name);
std::string ensure_unique_filepath(const std::string& dir, const std::string& desired_filename);
bool ensure_directory_exists_w(const std::wstring& dir);
bool is_http_url(const std::string& s);
std::string extract_url_host(const std::string& url);
bool host_matches_pattern(const std::string& host, const std::string& pattern);
bool is_site_excluded(const std::string& url, const std::string& excluded_sites);
const SiteLoginRule* find_site_login(const std::string& url, const std::vector<SiteLoginRule>& rules);
int resolve_max_connections_for_url(const std::string& url, const AppSettings& settings, int requested_conns = 0);

} // namespace opendm
