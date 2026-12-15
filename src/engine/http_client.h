#pragma once

#include "../common/types.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

namespace opendm {

struct HttpRequestOptions {
    std::string referer;
    std::string cookies;
    std::string user_agent;
    std::string auth_user;
    std::string auth_pass;
    std::string if_range;
    ProxyMode proxy_mode = ProxyMode::System;
    std::string proxy_host;
    int proxy_port = 8080;
    std::string proxy_user;
    std::string proxy_pass;
    std::string proxy_bypass;
    int timeout_sec = 20;
};

HttpRequestOptions make_http_options(const DownloadItem& item, const AppSettings& settings);

class HttpStream {
public:
    HttpStream() = default;
    ~HttpStream();
    HttpStream(const HttpStream&) = delete;
    HttpStream& operator=(const HttpStream&) = delete;

    bool read(uint8_t* buf, size_t cap, size_t& out_read, std::string* err = nullptr);
    void abort();

    int status_code() const { return status_code_; }
    uint64_t content_length() const { return content_length_; }
    bool has_content_length() const { return has_content_length_; }
    std::string final_url() const { return final_url_; }
    std::string etag() const { return etag_; }
    std::string last_modified() const { return last_modified_; }
    std::string content_type() const { return content_type_; }

private:
    friend class HttpClient;
    std::mutex mu_;
    HINTERNET hSession_ = nullptr;
    HINTERNET hConnect_ = nullptr;
    HINTERNET hRequest_ = nullptr;
    bool aborted_ = false;
    int status_code_ = 0;
    uint64_t content_length_ = 0;
    bool has_content_length_ = false;
    std::string final_url_;
    std::string etag_;
    std::string last_modified_;
    std::string content_type_;
};

class HttpClient {
public:
    static ProbeResult probe_url(const std::string& url, const HttpRequestOptions& opts);

    static bool get_bytes(const std::string& url, const HttpRequestOptions& opts,
                          std::string& out_body, size_t max_bytes = 8 * 1024 * 1024,
                          std::string* out_final_url = nullptr,
                          std::string* out_content_type = nullptr,
                          int* out_status = nullptr,
                          std::string* out_err = nullptr);

    static std::unique_ptr<HttpStream> open_range_stream(
        const std::string& url, const HttpRequestOptions& opts,
        bool use_range, uint64_t start_byte, uint64_t end_byte,
        std::string* out_err = nullptr);

    // Resolves a potentially relative URI against a base URL (used by HLS / Site Grabber)
    static std::string resolve_url(const std::string& base_url, const std::string& rel_url);
};

} // namespace opendm
