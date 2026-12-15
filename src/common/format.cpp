#include "format.h"
#include "utf8.h"

#include <cstdio>
#include <ctime>
#include <sstream>

namespace opendm {

std::string format_bytes(uint64_t bytes) {
    char buf[64];
    if (bytes < 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.2f KB", static_cast<double>(bytes) / 1024.0);
    } else if (bytes < 1024ULL * 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    }
    return buf;
}

std::string format_speed(double bytes_per_sec) {
    if (bytes_per_sec <= 0.5) return "0 B/s";
    char buf[64];
    if (bytes_per_sec < 1024.0) {
        std::snprintf(buf, sizeof(buf), "%.0f B/s", bytes_per_sec);
    } else if (bytes_per_sec < 1024.0 * 1024.0) {
        std::snprintf(buf, sizeof(buf), "%.2f KB/s", bytes_per_sec / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f MB/s", bytes_per_sec / (1024.0 * 1024.0));
    }
    return buf;
}

std::string format_eta(int64_t seconds) {
    if (seconds < 0) return "";
    if (seconds == 0) return "0 sec";
    int64_t h = seconds / 3600;
    int64_t m = (seconds % 3600) / 60;
    int64_t s = seconds % 60;
    char buf[64];
    if (h > 0) {
        std::snprintf(buf, sizeof(buf), "%lldh %lldm %llds",
                      static_cast<long long>(h), static_cast<long long>(m), static_cast<long long>(s));
    } else if (m > 0) {
        std::snprintf(buf, sizeof(buf), "%lldm %llds",
                      static_cast<long long>(m), static_cast<long long>(s));
    } else {
        std::snprintf(buf, sizeof(buf), "%llds", static_cast<long long>(s));
    }
    return buf;
}

std::string format_timestamp(int64_t unix_sec) {
    if (unix_sec <= 0) return "";
    std::time_t tt = static_cast<std::time_t>(unix_sec);
    std::tm tm_val{};
#ifdef _WIN32
    localtime_s(&tm_val, &tt);
#else
    localtime_r(&tt, &tm_val);
#endif
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                  tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday,
                  tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec);
    return buf;
}

int64_t current_unix_timestamp() {
    return static_cast<int64_t>(std::time(nullptr));
}

static bool is_digits_only(const std::string& s) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

std::vector<std::string> expand_batch_url(const std::string& pattern, size_t max_results) {
    std::string trimmed = trim_ascii(pattern);
    if (trimmed.empty()) return {};

    size_t lb = trimmed.find('[');
    size_t rb = (lb == std::string::npos) ? std::string::npos : trimmed.find(']', lb + 1);
    if (lb == std::string::npos || rb == std::string::npos) {
        return {trimmed};
    }

    std::string inside = trimmed.substr(lb + 1, rb - lb - 1);
    size_t dash = inside.find('-');
    if (dash == std::string::npos || dash == 0 || dash + 1 >= inside.size()) {
        return {trimmed};
    }

    std::string lhs = inside.substr(0, dash);
    std::string rhs = inside.substr(dash + 1);
    std::string prefix = trimmed.substr(0, lb);
    std::string suffix = trimmed.substr(rb + 1);

    std::vector<std::string> tokens;
    if (is_digits_only(lhs) && is_digits_only(rhs)) {
        long long a = std::stoll(lhs);
        long long b = std::stoll(rhs);
        size_t width = (lhs.size() > 1 && lhs[0] == '0') ? lhs.size() : 0;
        if (rhs.size() > 1 && rhs[0] == '0' && rhs.size() > width) {
            width = rhs.size();
        }
        long long step = (a <= b) ? 1 : -1;
        for (long long v = a; tokens.size() < max_results; v += step) {
            std::string num = std::to_string(v);
            if (width > num.size()) {
                num.insert(0, width - num.size(), '0');
            }
            tokens.push_back(num);
            if (v == b) break;
        }
    } else if (lhs.size() == 1 && rhs.size() == 1 &&
               ((lhs[0] >= 'a' && lhs[0] <= 'z' && rhs[0] >= 'a' && rhs[0] <= 'z') ||
                (lhs[0] >= 'A' && lhs[0] <= 'Z' && rhs[0] >= 'A' && rhs[0] <= 'Z'))) {
        int step = (lhs[0] <= rhs[0]) ? 1 : -1;
        for (int c = lhs[0]; tokens.size() < max_results; c += step) {
            tokens.emplace_back(1, static_cast<char>(c));
            if (c == rhs[0]) break;
        }
    } else {
        return {trimmed};
    }

    std::vector<std::string> out;
    for (const auto& tok : tokens) {
        auto rest = expand_batch_url(prefix + tok + suffix, max_results - out.size());
        for (auto& u : rest) {
            if (out.size() >= max_results) break;
            out.push_back(std::move(u));
        }
    }
    return out;
}

std::vector<ImportedUrlEntry> parse_url_list_text(const std::string& text) {
    std::vector<ImportedUrlEntry> entries;
    std::istringstream iss(text);
    std::string line;
    bool in_ef2_block = false;
    ImportedUrlEntry current;

    auto flush_block = [&]() {
        if (in_ef2_block && is_http_url(current.url)) {
            entries.push_back(current);
        }
        in_ef2_block = false;
        current = ImportedUrlEntry{};
    };

    while (std::getline(iss, line)) {
        std::string t = trim_ascii(line);
        if (t.empty() || t[0] == '#' || t[0] == ';') continue;
        if (t == "<") {
            flush_block();
            in_ef2_block = true;
            continue;
        }
        if (t == ">") {
            flush_block();
            continue;
        }
        if (in_ef2_block) {
            if (current.url.empty() && is_http_url(t)) {
                current.url = t;
            } else if (t.rfind("referer:", 0) == 0) {
                current.referer = trim_ascii(t.substr(8));
            } else if (t.rfind("cookie:", 0) == 0) {
                current.cookies = trim_ascii(t.substr(7));
            } else if (t.rfind("User-Agent:", 0) == 0) {
                current.user_agent = trim_ascii(t.substr(11));
            } else if (t.rfind("filename:", 0) == 0) {
                current.filename = trim_ascii(t.substr(9));
            } else if (t.rfind("description:", 0) == 0) {
                current.description = trim_ascii(t.substr(12));
            }
        } else if (is_http_url(t)) {
            ImportedUrlEntry e;
            e.url = t;
            entries.push_back(std::move(e));
        }
    }
    flush_block();
    return entries;
}

std::string export_downloads_to_ef2(const std::vector<DownloadItem>& items) {
    std::string out;
    for (const auto& item : items) {
        if (!is_http_url(item.url)) continue;
        out += "<\r\n";
        out += item.url + "\r\n";
        if (!item.filename.empty()) out += "filename: " + item.filename + "\r\n";
        if (!item.referer.empty()) out += "referer: " + item.referer + "\r\n";
        if (!item.cookies.empty()) out += "cookie: " + item.cookies + "\r\n";
        if (!item.user_agent.empty()) out += "User-Agent: " + item.user_agent + "\r\n";
        if (!item.description.empty()) out += "description: " + item.description + "\r\n";
        out += ">\r\n";
    }
    return out;
}

std::string export_downloads_to_txt(const std::vector<DownloadItem>& items) {
    std::string out;
    for (const auto& item : items) {
        if (!is_http_url(item.url)) continue;
        out += item.url + "\r\n";
    }
    return out;
}

} // namespace opendm
