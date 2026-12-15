#include "utf8.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <sstream>

namespace opendm {

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        needed = MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        if (needed <= 0) return {};
        std::wstring out(needed, L'\0');
        MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
        return out;
    }
    std::wstring out(needed, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::string wide_to_utf8(const std::wstring& ws) {
    if (ws.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(needed, '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::string ascii_lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string ascii_upper(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string trim_ascii(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string url_decode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hex_val(s[i + 1]);
            int lo = hex_val(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string sanitize_filename(const std::string& name) {
    std::string s = trim_ascii(name);
    // Strip any path separators so callers cannot traverse directories
    size_t slash = s.find_last_of("/\\");
    if (slash != std::string::npos) {
        s = s.substr(slash + 1);
    }
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c < 32 || c == '<' || c == '>' || c == ':' || c == '"' ||
            c == '/' || c == '\\' || c == '|' || c == '?' || c == '*') {
            out.push_back('_');
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) {
        out.pop_back();
    }
    out = trim_ascii(out);
    if (out.empty() || out == "." || out == "..") {
        return "download.bin";
    }
    // Guard Windows reserved device names
    std::string upper = ascii_upper(out);
    size_t dot = upper.find('.');
    std::string stem = (dot == std::string::npos) ? upper : upper.substr(0, dot);
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
        (stem.size() == 4 && (stem.rfind("COM", 0) == 0 || stem.rfind("LPT", 0) == 0) &&
         stem[3] >= '1' && stem[3] <= '9')) {
        out = "_" + out;
    }
    if (out.size() > 200) {
        size_t ext_pos = out.rfind('.');
        std::string ext = (ext_pos != std::string::npos && out.size() - ext_pos <= 16) ? out.substr(ext_pos) : "";
        out = out.substr(0, 200 - ext.size()) + ext;
    }
    return out;
}

std::string extract_filename_from_url(const std::string& url) {
    std::string clean = url;
    size_t frag = clean.find('#');
    if (frag != std::string::npos) clean.resize(frag);
    size_t query = clean.find('?');
    if (query != std::string::npos) clean.resize(query);

    size_t scheme_end = clean.find("://");
    size_t path_start = (scheme_end == std::string::npos) ? 0 : clean.find('/', scheme_end + 3);
    if (path_start == std::string::npos) {
        return "download.bin";
    }
    std::string path = clean.substr(path_start);
    while (!path.empty() && path.back() == '/') path.pop_back();
    size_t slash = path.find_last_of('/');
    std::string leaf = (slash == std::string::npos) ? path : path.substr(slash + 1);
    leaf = url_decode(leaf);
    if (leaf.empty()) return "download.bin";
    return sanitize_filename(leaf);
}

std::string extract_filename_from_content_disposition(const std::string& header) {
    if (header.empty()) return {};
    std::string lower = ascii_lower(header);

    // Prefer RFC 5987 filename*=UTF-8''...
    size_t pos = lower.find("filename*=");
    if (pos != std::string::npos) {
        size_t val_start = pos + 10;
        size_t semi = header.find(';', val_start);
        std::string val = trim_ascii(header.substr(val_start, semi == std::string::npos ? std::string::npos : semi - val_start));
        if (!val.empty() && val.front() == '"' && val.back() == '"' && val.size() >= 2) {
            val = val.substr(1, val.size() - 2);
        }
        size_t q1 = val.find("''");
        if (q1 != std::string::npos) {
            val = val.substr(q1 + 2);
        }
        val = sanitize_filename(url_decode(val));
        if (!val.empty()) return val;
    }

    pos = lower.find("filename=");
    if (pos != std::string::npos) {
        size_t val_start = pos + 9;
        std::string rest = trim_ascii(header.substr(val_start));
        std::string val;
        if (!rest.empty() && rest.front() == '"') {
            size_t endq = rest.find('"', 1);
            val = (endq == std::string::npos) ? rest.substr(1) : rest.substr(1, endq - 1);
        } else {
            size_t semi = rest.find(';');
            val = trim_ascii(semi == std::string::npos ? rest : rest.substr(0, semi));
        }
        val = sanitize_filename(url_decode(val));
        if (!val.empty()) return val;
    }
    return {};
}

std::string get_file_extension_upper(const std::string& filename) {
    size_t dot = filename.rfind('.');
    if (dot == std::string::npos || dot + 1 >= filename.size()) return {};
    return ascii_upper(filename.substr(dot + 1));
}

std::string guess_category_for_filename(const std::string& filename, const std::vector<CategoryRule>& rules) {
    std::string ext = get_file_extension_upper(filename);
    if (ext.empty()) return "General";
    for (const auto& rule : rules) {
        std::istringstream iss(rule.extensions);
        std::string token;
        while (iss >> token) {
            token = ascii_upper(token);
            if (token == ext) {
                return rule.name;
            }
            if (!token.empty() && token.back() == '*') {
                std::string prefix = token.substr(0, token.size() - 1);
                if (ext.rfind(prefix, 0) == 0) {
                    return rule.name;
                }
            }
        }
    }
    return "General";
}

std::string get_default_dir_for_category(const std::string& category, const AppSettings& settings) {
    for (const auto& rule : settings.categories) {
        if (ascii_lower(rule.name) == ascii_lower(category) && !rule.default_dir.empty()) {
            return rule.default_dir;
        }
    }
    return settings.default_save_dir;
}

std::wstring join_path_w(const std::wstring& dir, const std::wstring& name) {
    if (dir.empty()) return name;
    if (dir.back() == L'\\' || dir.back() == L'/') return dir + name;
    return dir + L"\\" + name;
}

static bool file_or_part_exists_w(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES) return true;
    std::wstring part = path + L".opendm.part";
    return GetFileAttributesW(part.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::string ensure_unique_filepath(const std::string& dir, const std::string& desired_filename) {
    std::string clean = sanitize_filename(desired_filename);
    std::wstring wdir = utf8_to_wide(dir);
    std::wstring candidate = join_path_w(wdir, utf8_to_wide(clean));
    if (!file_or_part_exists_w(candidate)) {
        return clean;
    }
    size_t dot = clean.rfind('.');
    std::string stem = (dot == std::string::npos) ? clean : clean.substr(0, dot);
    std::string ext = (dot == std::string::npos) ? "" : clean.substr(dot);
    for (int i = 1; i < 10000; ++i) {
        std::string numbered = stem + " (" + std::to_string(i) + ")" + ext;
        if (!file_or_part_exists_w(join_path_w(wdir, utf8_to_wide(numbered)))) {
            return numbered;
        }
    }
    return clean;
}

bool ensure_directory_exists_w(const std::wstring& dir) {
    if (dir.empty()) return false;
    DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        return true;
    }
    std::wstring current;
    current.reserve(dir.size());
    for (size_t i = 0; i < dir.size(); ++i) {
        wchar_t ch = dir[i];
        current.push_back(ch);
        if ((ch == L'\\' || ch == L'/') || i + 1 == dir.size()) {
            if (current.size() <= 3 && current.find(L':') != std::wstring::npos) {
                continue;
            }
            if (current == L"\\\\" || current == L"//") continue;
            CreateDirectoryW(current.c_str(), nullptr);
        }
    }
    attr = GetFileAttributesW(dir.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool is_http_url(const std::string& s) {
    std::string t = ascii_lower(trim_ascii(s));
    return t.rfind("http://", 0) == 0 || t.rfind("https://", 0) == 0;
}

std::string extract_url_host(const std::string& url) {
    size_t pos = url.find("://");
    if (pos == std::string::npos) return {};
    size_t start = pos + 3;
    size_t end = url.find_first_of("/?#", start);
    std::string auth = (end == std::string::npos) ? url.substr(start) : url.substr(start, end - start);
    size_t at = auth.rfind('@');
    if (at != std::string::npos) auth = auth.substr(at + 1);
    size_t colon = auth.rfind(':');
    if (colon != std::string::npos && auth.find(']') == std::string::npos) {
        auth = auth.substr(0, colon);
    }
    return ascii_lower(auth);
}

static bool wildcard_match_ci(const std::string& pat, const std::string& str) {
    size_t p = 0, s = 0, star = std::string::npos, match = 0;
    while (s < str.size()) {
        if (p < pat.size() && (pat[p] == '?' || pat[p] == str[s])) {
            ++p;
            ++s;
        } else if (p < pat.size() && pat[p] == '*') {
            star = p++;
            match = s;
        } else if (star != std::string::npos) {
            p = star + 1;
            s = ++match;
        } else {
            return false;
        }
    }
    while (p < pat.size() && pat[p] == '*') ++p;
    return p == pat.size();
}

bool host_matches_pattern(const std::string& host_in, const std::string& pattern_in) {
    std::string host = ascii_lower(trim_ascii(host_in));
    std::string pat = ascii_lower(trim_ascii(pattern_in));
    if (host.empty() || pat.empty()) return false;

    // Strip optional scheme / path if user pasted a URL into host pattern
    size_t scheme = pat.find("://");
    if (scheme != std::string::npos) {
        pat = pat.substr(scheme + 3);
    }
    size_t slash = pat.find_first_of("/?#");
    if (slash != std::string::npos) pat.resize(slash);
    size_t colon = pat.rfind(':');
    if (colon != std::string::npos && pat.find(']') == std::string::npos) {
        pat.resize(colon);
    }
    if (pat.empty()) return false;

    if (pat.rfind("*.", 0) == 0) {
        std::string bare = pat.substr(2);
        if (host == bare) return true;
        std::string suffix = "." + bare;
        return host.size() >= suffix.size() &&
               host.compare(host.size() - suffix.size(), suffix.size(), suffix) == 0;
    }
    if (pat.find('*') != std::string::npos || pat.find('?') != std::string::npos) {
        return wildcard_match_ci(pat, host);
    }
    return host == pat || (host.size() > pat.size() &&
                           host[host.size() - pat.size() - 1] == '.' &&
                           host.compare(host.size() - pat.size(), pat.size(), pat) == 0);
}

bool is_site_excluded(const std::string& url, const std::string& excluded_sites) {
    if (excluded_sites.empty()) return false;
    std::string host = extract_url_host(url);
    if (host.empty()) return false;
    std::istringstream iss(excluded_sites);
    std::string line;
    while (std::getline(iss, line)) {
        std::string pat = trim_ascii(line);
        if (!pat.empty() && host_matches_pattern(host, pat)) {
            return true;
        }
    }
    return false;
}

const SiteLoginRule* find_site_login(const std::string& url, const std::vector<SiteLoginRule>& rules) {
    std::string host = extract_url_host(url);
    if (host.empty()) return nullptr;
    for (const auto& r : rules) {
        if (!r.host_pattern.empty() && host_matches_pattern(host, r.host_pattern)) {
            return &r;
        }
    }
    return nullptr;
}

int resolve_max_connections_for_url(const std::string& url, const AppSettings& settings, int requested_conns) {
    int base = (requested_conns > 0) ? requested_conns : settings.default_connections;
    if (base < 1) base = 1;
    if (base > 32) base = 32;

    std::string host = extract_url_host(url);
    if (host.empty()) return base;

    for (const auto& r : settings.host_connection_rules) {
        if (!r.host_pattern.empty() && host_matches_pattern(host, r.host_pattern)) {
            int rule_cap = r.max_connections;
            if (rule_cap < 1) rule_cap = 1;
            if (rule_cap > 32) rule_cap = 32;
            if (requested_conns > 0) {
                return base < rule_cap ? base : rule_cap;
            }
            return rule_cap;
        }
    }
    return base;
}

} // namespace opendm
