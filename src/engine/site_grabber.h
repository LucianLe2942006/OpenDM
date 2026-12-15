#pragma once

#include "../common/types.h"
#include "http_client.h"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace opendm {

enum class GrabberFilter : int {
    All = 0,
    Images = 1,
    Audio = 2,
    Video = 3,
    Documents = 4,
    Archives = 5
};

struct GrabbedResource {
    std::string url;
    std::string filename;
    std::string category;
    std::string source_page;
};

struct GrabberOptions {
    std::string start_url;
    int max_depth = 1;           // 1..3
    int max_pages = 30;
    bool same_domain_only = true;
    GrabberFilter filter = GrabberFilter::All;
    HttpRequestOptions http_opts;
};

class SiteGrabber {
public:
    static std::vector<GrabbedResource> crawl(
        const GrabberOptions& opts,
        const AppSettings& settings,
        const std::atomic<bool>& cancel_flag,
        std::function<void(const std::string& status_msg)> on_progress = nullptr);

    static bool matches_filter(const std::string& ext_upper, GrabberFilter filter);
};

} // namespace opendm
