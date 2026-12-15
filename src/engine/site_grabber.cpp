#include "site_grabber.h"
#include "../common/utf8.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <queue>
#include <set>
#include <utility>

namespace opendm {

bool SiteGrabber::matches_filter(const std::string& ext_upper, GrabberFilter filter) {
    if (filter == GrabberFilter::All) return true;
    if (ext_upper.empty()) return false;
    auto in_list = [&](const char* list_csv) {
        std::string hay = list_csv;
        size_t p = 0;
        while (p < hay.size()) {
            size_t c = hay.find(',', p);
            std::string tok = (c == std::string::npos) ? hay.substr(p) : hay.substr(p, c - p);
            if (tok == ext_upper) return true;
            if (c == std::string::npos) break;
            p = c + 1;
        }
        return false;
    };
    switch (filter) {
        case GrabberFilter::Images:    return in_list("JPG,JPEG,PNG,GIF,WEBP,BMP,SVG,ICO,TIF,TIFF,AVIF");
        case GrabberFilter::Audio:     return in_list("MP3,AAC,FLAC,WAV,OGG,M4A,WMA,OPUS");
        case GrabberFilter::Video:     return in_list("MP4,MKV,WEBM,AVI,MOV,FLV,WMV,M4V,M3U8,TS");
        case GrabberFilter::Documents: return in_list("PDF,DOC,DOCX,XLS,XLSX,PPT,PPTX,TXT,CSV,EPUB,RTF");
        case GrabberFilter::Archives:  return in_list("ZIP,RAR,7Z,TAR,GZ,BZ2,XZ,ISO,CAB,EXE,MSI");
        default: return true;
    }
}

static std::string strip_fragment(const std::string& url) {
    size_t pos = url.find('#');
    return (pos == std::string::npos) ? url : url.substr(0, pos);
}

static bool looks_like_html_page(const std::string& url, const std::string& ct) {
    std::string lct = ascii_lower(ct);
    if (!lct.empty()) {
        return lct.find("text/html") != std::string::npos || lct.find("application/xhtml") != std::string::npos;
    }
    std::string ext = get_file_extension_upper(extract_filename_from_url(url));
    return ext.empty() || ext == "HTML" || ext == "HTM" || ext == "PHP" || ext == "ASP" || ext == "ASPX";
}

static std::vector<std::pair<std::string, bool>> extract_links_from_html(const std::string& html) {
    // Returns (raw_url, is_navigation_anchor)
    std::vector<std::pair<std::string, bool>> out;
    std::string lower = ascii_lower(html);
    const char* attrs[] = {"href=", "src=", "data-src=", "poster="};
    for (const char* attr : attrs) {
        size_t alen = std::strlen(attr);
        size_t pos = 0;
        bool is_href = (attr[0] == 'h');
        while ((pos = lower.find(attr, pos)) != std::string::npos) {
            // Ensure attribute boundary
            if (pos > 0 && std::isalnum(static_cast<unsigned char>(lower[pos - 1]))) {
                pos += alen;
                continue;
            }
            size_t v = pos + alen;
            while (v < html.size() && (html[v] == ' ' || html[v] == '\t')) ++v;
            if (v >= html.size()) break;
            std::string val;
            if (html[v] == '"' || html[v] == '\'') {
                char q = html[v++];
                size_t endq = html.find(q, v);
                if (endq == std::string::npos) break;
                val = html.substr(v, endq - v);
                pos = endq + 1;
            } else {
                size_t endw = v;
                while (endw < html.size() && html[endw] != ' ' && html[endw] != '>' && html[endw] != '\n' && html[endw] != '\r') {
                    ++endw;
                }
                val = html.substr(v, endw - v);
                pos = endw;
            }
            val = trim_ascii(val);
            if (val.empty() || val[0] == '#') continue;
            std::string lv = ascii_lower(val);
            if (lv.rfind("javascript:", 0) == 0 || lv.rfind("mailto:", 0) == 0 || lv.rfind("data:", 0) == 0) {
                continue;
            }
            out.emplace_back(val, is_href);
        }
    }
    return out;
}

std::vector<GrabbedResource> SiteGrabber::crawl(
    const GrabberOptions& opts,
    const AppSettings& settings,
    const std::atomic<bool>& cancel_flag,
    std::function<void(const std::string& status_msg)> on_progress) {

    std::vector<GrabbedResource> results;
    if (!is_http_url(opts.start_url)) return results;

    std::string root_host = extract_url_host(opts.start_url);
    int max_depth = std::max(1, std::min(3, opts.max_depth));
    int max_pages = std::max(1, std::min(200, opts.max_pages));

    std::set<std::string> visited_pages;
    std::set<std::string> seen_resources;
    std::queue<std::pair<std::string, int>> q;
    q.push({strip_fragment(opts.start_url), 0});
    visited_pages.insert(strip_fragment(opts.start_url));

    int pages_fetched = 0;
    while (!q.empty() && !cancel_flag.load() && pages_fetched < max_pages) {
        auto [page_url, depth] = q.front();
        q.pop();

        if (on_progress) {
            on_progress("Crawling (" + std::to_string(pages_fetched + 1) + "): " + page_url);
        }

        std::string html, final_url, ct;
        if (!HttpClient::get_bytes(page_url, opts.http_opts, html, 4 * 1024 * 1024, &final_url, &ct)) {
            continue;
        }
        ++pages_fetched;
        if (!looks_like_html_page(final_url.empty() ? page_url : final_url, ct)) {
            continue;
        }

        std::string base = final_url.empty() ? page_url : final_url;
        auto raw_links = extract_links_from_html(html);
        for (const auto& [raw, is_href] : raw_links) {
            if (cancel_flag.load()) break;
            std::string abs_url = strip_fragment(HttpClient::resolve_url(base, raw));
            if (!is_http_url(abs_url)) continue;

            if (opts.same_domain_only && extract_url_host(abs_url) != root_host) {
                continue;
            }

            std::string fname = extract_filename_from_url(abs_url);
            std::string ext = get_file_extension_upper(fname);

            bool has_resource_ext = !ext.empty() && ext != "HTML" && ext != "HTM" && ext != "PHP" &&
                                    ext != "ASP" && ext != "ASPX" && ext != "JSP" && ext != "CSS" && ext != "JS";

            if (has_resource_ext && matches_filter(ext, opts.filter)) {
                if (seen_resources.insert(abs_url).second) {
                    GrabbedResource gr;
                    gr.url = abs_url;
                    gr.filename = fname;
                    gr.category = guess_category_for_filename(fname, settings.categories);
                    gr.source_page = base;
                    results.push_back(std::move(gr));
                }
            } else if (opts.filter == GrabberFilter::All && !is_href) {
                if (seen_resources.insert(abs_url).second) {
                    GrabbedResource gr;
                    gr.url = abs_url;
                    gr.filename = fname;
                    gr.category = guess_category_for_filename(fname, settings.categories);
                    gr.source_page = base;
                    results.push_back(std::move(gr));
                }
            }

            if (is_href && depth + 1 < max_depth && !has_resource_ext) {
                if (visited_pages.insert(abs_url).second) {
                    q.push({abs_url, depth + 1});
                }
            }
        }
    }

    if (on_progress) {
        on_progress("Done. Found " + std::to_string(results.size()) + " resource(s).");
    }
    return results;
}

} // namespace opendm
