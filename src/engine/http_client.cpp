#include "http_client.h"
#include "../common/utf8.h"
#include "../common/version.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace opendm {

static std::string format_win32_error(DWORD code) {
    wchar_t* msg = nullptr;
    DWORD len = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
    if (len == 0 || !msg) {
        // Also try winhttp module message table
        HMODULE hMod = GetModuleHandleW(L"winhttp.dll");
        if (hMod) {
            len = FormatMessageW(
                FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_HMODULE | FORMAT_MESSAGE_IGNORE_INSERTS,
                hMod, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
        }
    }
    std::string out;
    if (len > 0 && msg) {
        out = trim_ascii(wide_to_utf8(msg));
        LocalFree(msg);
    }
    if (out.empty()) {
        out = "WinHTTP error " + std::to_string(code);
    }
    return out;
}

HttpRequestOptions make_http_options(const DownloadItem& item, const AppSettings& settings) {
    HttpRequestOptions o;
    o.referer = item.referer;
    o.cookies = item.cookies;
    o.user_agent = item.user_agent.empty() ? settings.user_agent : item.user_agent;
    o.auth_user = item.auth_user;
    o.auth_pass = item.auth_pass;
    o.proxy_mode = settings.proxy_mode;
    o.proxy_host = settings.proxy_host;
    o.proxy_port = settings.proxy_port;
    o.proxy_user = settings.proxy_user;
    o.proxy_pass = settings.proxy_pass;
    o.proxy_bypass = settings.proxy_bypass;
    o.timeout_sec = settings.connect_timeout_sec > 0 ? settings.connect_timeout_sec : 20;
    return o;
}

static HINTERNET create_winhttp_session(const HttpRequestOptions& opts) {
    std::wstring ua = utf8_to_wide(opts.user_agent.empty() ? "OpenDM/" OPENDM_VERSION_STR : opts.user_agent);
    DWORD access_type = WINHTTP_ACCESS_TYPE_DEFAULT_PROXY;
    std::wstring proxy_str;
    std::wstring bypass_str;
    LPCWSTR p_name = WINHTTP_NO_PROXY_NAME;
    LPCWSTR p_bypass = WINHTTP_NO_PROXY_BYPASS;

    if (opts.proxy_mode == ProxyMode::None) {
        access_type = WINHTTP_ACCESS_TYPE_NO_PROXY;
    } else if (opts.proxy_mode == ProxyMode::Manual && !opts.proxy_host.empty()) {
        access_type = WINHTTP_ACCESS_TYPE_NAMED_PROXY;
        proxy_str = utf8_to_wide(opts.proxy_host + ":" + std::to_string(opts.proxy_port > 0 ? opts.proxy_port : 8080));
        p_name = proxy_str.c_str();
        if (!opts.proxy_bypass.empty()) {
            bypass_str = utf8_to_wide(opts.proxy_bypass);
            p_bypass = bypass_str.c_str();
        }
    } else {
        // Use automatic proxy on Windows 8.1+ if available, else default proxy
        access_type = WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
    }

    HINTERNET hSession = WinHttpOpen(ua.c_str(), access_type, p_name, p_bypass, 0);
    if (!hSession && access_type == WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY) {
        hSession = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!hSession) return nullptr;

    DWORD protos = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
    protos |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
    WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof(protos));

    int timeout_ms = (opts.timeout_sec > 0 ? opts.timeout_sec : 20) * 1000;
    WinHttpSetTimeouts(hSession, timeout_ms, timeout_ms, timeout_ms, timeout_ms);
    return hSession;
}

static bool crack_url_w(const std::string& url, URL_COMPONENTSW& uc,
                        std::wstring& host, std::wstring& path, std::wstring& user, std::wstring& pass) {
    std::wstring wurl = utf8_to_wide(url);
    host.resize(512);
    path.resize(8192);
    user.resize(256);
    pass.resize(256);

    ZeroMemory(&uc, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host.data();
    uc.dwHostNameLength = static_cast<DWORD>(host.size());
    uc.lpszUrlPath = path.data();
    uc.dwUrlPathLength = static_cast<DWORD>(path.size());
    uc.lpszUserName = user.data();
    uc.dwUserNameLength = static_cast<DWORD>(user.size());
    uc.lpszPassword = pass.data();
    uc.dwPasswordLength = static_cast<DWORD>(pass.size());

    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        return false;
    }
    host.resize(uc.dwHostNameLength);
    path.resize(uc.dwUrlPathLength);
    user.resize(uc.dwUserNameLength);
    pass.resize(uc.dwPasswordLength);
    if (path.empty()) path = L"/";
    return !host.empty();
}

static std::string query_header_utf8(HINTERNET hRequest, DWORD info_level) {
    DWORD size = 0;
    WinHttpQueryHeaders(hRequest, info_level, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &size, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0) return {};
    std::wstring buf(size / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(hRequest, info_level, WINHTTP_HEADER_NAME_BY_INDEX, buf.data(), &size, WINHTTP_NO_HEADER_INDEX)) {
        return {};
    }
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    return wide_to_utf8(buf);
}

static std::string query_final_url_utf8(HINTERNET hRequest, const std::string& fallback) {
    DWORD size = 0;
    WinHttpQueryOption(hRequest, WINHTTP_OPTION_URL, nullptr, &size);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0) return fallback;
    std::wstring buf(size / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryOption(hRequest, WINHTTP_OPTION_URL, buf.data(), &size)) return fallback;
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    std::string out = wide_to_utf8(buf);
    return out.empty() ? fallback : out;
}

static void apply_common_headers(HINTERNET hRequest, const HttpRequestOptions& opts,
                                 const std::wstring& url_user, const std::wstring& url_pass,
                                 const std::string& extra_headers) {
    std::string hdrs;
    if (!opts.referer.empty()) hdrs += "Referer: " + opts.referer + "\r\n";
    if (!opts.cookies.empty()) hdrs += "Cookie: " + opts.cookies + "\r\n";
    hdrs += extra_headers;
    if (!hdrs.empty()) {
        std::wstring wh = utf8_to_wide(hdrs);
        WinHttpAddRequestHeaders(hRequest, wh.c_str(), static_cast<DWORD>(wh.size()), WINHTTP_ADDREQ_FLAG_ADD);
    }

    std::wstring u = !opts.auth_user.empty() ? utf8_to_wide(opts.auth_user) : url_user;
    std::wstring p = !opts.auth_pass.empty() ? utf8_to_wide(opts.auth_pass) : url_pass;
    if (!u.empty()) {
        WinHttpSetCredentials(hRequest, WINHTTP_AUTH_TARGET_SERVER, WINHTTP_AUTH_SCHEME_BASIC, u.c_str(), p.c_str(), nullptr);
    }
    if (opts.proxy_mode == ProxyMode::Manual && !opts.proxy_user.empty()) {
        std::wstring pu = utf8_to_wide(opts.proxy_user);
        std::wstring pp = utf8_to_wide(opts.proxy_pass);
        WinHttpSetCredentials(hRequest, WINHTTP_AUTH_TARGET_PROXY, WINHTTP_AUTH_SCHEME_BASIC, pu.c_str(), pp.c_str(), nullptr);
    }
}

static bool parse_content_range(const std::string& cr, uint64_t& out_start, uint64_t& out_total) {
    // Examples: "bytes 0-0/123456" or "bytes 0-99/*"
    std::string lower = ascii_lower(trim_ascii(cr));
    if (lower.rfind("bytes ", 0) != 0) return false;
    size_t dash = lower.find('-', 6);
    size_t slash = lower.find('/', 6);
    if (dash == std::string::npos || slash == std::string::npos || slash < dash) return false;
    std::string start_s = trim_ascii(lower.substr(6, dash - 6));
    std::string total_s = trim_ascii(lower.substr(slash + 1));
    if (start_s.empty() || total_s.empty() || total_s == "*") return false;
    out_start = std::strtoull(start_s.c_str(), nullptr, 10);
    out_total = std::strtoull(total_s.c_str(), nullptr, 10);
    return out_total > 0;
}

static std::string infer_ext_from_content_type(const std::string& content_type) {
    std::string ct = ascii_lower(trim_ascii(content_type));
    size_t semi = ct.find(';');
    if (semi != std::string::npos) ct.resize(semi);
    ct = trim_ascii(ct);
    if (ct == "image/jpeg" || ct == "image/jpg") return ".jpg";
    if (ct == "image/png") return ".png";
    if (ct == "image/webp") return ".webp";
    if (ct == "image/gif") return ".gif";
    if (ct == "image/avif") return ".avif";
    if (ct == "image/svg+xml") return ".svg";
    if (ct == "image/bmp") return ".bmp";
    if (ct == "application/pdf") return ".pdf";
    if (ct == "text/html") return ".html";
    if (ct == "video/mp4") return ".mp4";
    if (ct == "video/webm") return ".webm";
    if (ct == "audio/mpeg") return ".mp3";
    if (ct == "audio/mp4" || ct == "audio/x-m4a") return ".m4a";
    return "";
}

static bool is_hls_target(const std::string& url, const std::string& content_type) {
    std::string lower_ct = ascii_lower(content_type);
    if (lower_ct.find("mpegurl") != std::string::npos || lower_ct.find("x-mpegurl") != std::string::npos) {
        return true;
    }
    std::string clean = url;
    size_t q = clean.find_first_of("?#");
    if (q != std::string::npos) clean.resize(q);
    clean = ascii_lower(clean);
    return clean.size() >= 5 && clean.compare(clean.size() - 5, 5, ".m3u8") == 0;
}

HttpStream::~HttpStream() {
    abort();
}

void HttpStream::abort() {
    std::lock_guard<std::mutex> lk(mu_);
    aborted_ = true;
    if (hRequest_) { WinHttpCloseHandle(hRequest_); hRequest_ = nullptr; }
    if (hConnect_) { WinHttpCloseHandle(hConnect_); hConnect_ = nullptr; }
    if (hSession_) { WinHttpCloseHandle(hSession_); hSession_ = nullptr; }
}

bool HttpStream::read(uint8_t* buf, size_t cap, size_t& out_read, std::string* err) {
    out_read = 0;
    HINTERNET req = nullptr;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (aborted_ || !hRequest_) {
            if (err) *err = "Stream aborted";
            return false;
        }
        req = hRequest_;
    }
    DWORD bytes_read = 0;
    if (!WinHttpReadData(req, buf, static_cast<DWORD>(cap), &bytes_read)) {
        DWORD ec = GetLastError();
        if (err) *err = format_win32_error(ec);
        return false;
    }
    out_read = bytes_read;
    return true;
}

std::unique_ptr<HttpStream> HttpClient::open_range_stream(
    const std::string& url, const HttpRequestOptions& opts,
    bool use_range, uint64_t start_byte, uint64_t end_byte,
    std::string* out_err) {

    URL_COMPONENTSW uc{};
    std::wstring host, path, user, pass;
    if (!crack_url_w(url, uc, host, path, user, pass)) {
        if (out_err) *out_err = "Invalid URL: " + url;
        return nullptr;
    }

    HINTERNET hSession = create_winhttp_session(opts);
    if (!hSession) {
        if (out_err) *out_err = format_win32_error(GetLastError());
        return nullptr;
    }
    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), uc.nPort, 0);
    if (!hConnect) {
        if (out_err) *out_err = format_win32_error(GetLastError());
        WinHttpCloseHandle(hSession);
        return nullptr;
    }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        if (out_err) *out_err = format_win32_error(GetLastError());
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return nullptr;
    }

    std::string extra;
    if (use_range) {
        if (end_byte == UINT64_MAX) {
            extra += "Range: bytes=" + std::to_string(start_byte) + "-\r\n";
        } else {
            extra += "Range: bytes=" + std::to_string(start_byte) + "-" + std::to_string(end_byte) + "\r\n";
        }
        if (!opts.if_range.empty() && start_byte > 0) {
            extra += "If-Range: " + opts.if_range + "\r\n";
        }
    }
    apply_common_headers(hRequest, opts, user, pass, extra);

    if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(hRequest, nullptr)) {
        if (out_err) *out_err = format_win32_error(GetLastError());
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return nullptr;
    }

    DWORD status = 0;
    DWORD sz = sizeof(status);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);

    auto stream = std::make_unique<HttpStream>();
    stream->hSession_ = hSession;
    stream->hConnect_ = hConnect;
    stream->hRequest_ = hRequest;
    stream->status_code_ = static_cast<int>(status);
    stream->final_url_ = query_final_url_utf8(hRequest, url);
    stream->etag_ = query_header_utf8(hRequest, WINHTTP_QUERY_ETAG);
    stream->last_modified_ = query_header_utf8(hRequest, WINHTTP_QUERY_LAST_MODIFIED);
    stream->content_type_ = query_header_utf8(hRequest, WINHTTP_QUERY_CONTENT_TYPE);

    std::string cl = query_header_utf8(hRequest, WINHTTP_QUERY_CONTENT_LENGTH);
    if (!cl.empty()) {
        stream->content_length_ = std::strtoull(cl.c_str(), nullptr, 10);
        stream->has_content_length_ = true;
    }
    return stream;
}

static ProbeResult do_single_probe(const std::string& url, const HttpRequestOptions& opts, bool use_head) {
    ProbeResult res;
    URL_COMPONENTSW uc{};
    std::wstring host, path, user, pass;
    if (!crack_url_w(url, uc, host, path, user, pass)) {
        res.error_message = "Invalid URL";
        return res;
    }

    HINTERNET hSession = create_winhttp_session(opts);
    if (!hSession) {
        res.error_message = format_win32_error(GetLastError());
        return res;
    }
    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), uc.nPort, 0);
    if (!hConnect) {
        res.error_message = format_win32_error(GetLastError());
        WinHttpCloseHandle(hSession);
        return res;
    }
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, use_head ? L"HEAD" : L"GET", path.c_str(),
                                            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        res.error_message = format_win32_error(GetLastError());
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return res;
    }

    apply_common_headers(hRequest, opts, user, pass, use_head ? "" : "Range: bytes=0-0\r\n");

    if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(hRequest, nullptr)) {
        res.error_message = format_win32_error(GetLastError());
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return res;
    }

    DWORD status = 0;
    DWORD sz = sizeof(status);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);

    res.status_code = static_cast<int>(status);
    res.final_url = query_final_url_utf8(hRequest, url);
    res.content_type = query_header_utf8(hRequest, WINHTTP_QUERY_CONTENT_TYPE);
    res.etag = query_header_utf8(hRequest, WINHTTP_QUERY_ETAG);
    res.last_modified = query_header_utf8(hRequest, WINHTTP_QUERY_LAST_MODIFIED);

    std::string cd = query_header_utf8(hRequest, WINHTTP_QUERY_CONTENT_DISPOSITION);
    res.suggested_filename = extract_filename_from_content_disposition(cd);
    if (res.suggested_filename.empty()) {
        res.suggested_filename = extract_filename_from_url(res.final_url);
    }
    if (!res.suggested_filename.empty() && get_file_extension_upper(res.suggested_filename).empty()) {
        std::string ct_ext = infer_ext_from_content_type(res.content_type);
        if (!ct_ext.empty()) {
            res.suggested_filename += ct_ext;
        }
    }

    std::string cr = query_header_utf8(hRequest, WINHTTP_QUERY_CONTENT_RANGE);
    uint64_t cr_start = 0, cr_total = 0;
    if (status == 206 && parse_content_range(cr, cr_start, cr_total)) {
        res.total_size = cr_total;
        res.resumable = true;
    } else {
        std::string cl = query_header_utf8(hRequest, WINHTTP_QUERY_CONTENT_LENGTH);
        if (!cl.empty()) {
            res.total_size = std::strtoull(cl.c_str(), nullptr, 10);
        }
        std::string ar = ascii_lower(query_header_utf8(hRequest, WINHTTP_QUERY_ACCEPT_RANGES));
        res.resumable = (ar.find("bytes") != std::string::npos) && res.total_size > 0;
    }

    res.is_hls = is_hls_target(res.final_url, res.content_type);
    res.ok = (status >= 200 && status < 300);
    if (!res.ok) {
        res.error_message = "HTTP status " + std::to_string(res.status_code);
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return res;
}

ProbeResult HttpClient::probe_url(const std::string& url, const HttpRequestOptions& opts) {
    ProbeResult head_res = do_single_probe(url, opts, true);
    if (head_res.ok && ((head_res.total_size > 0 && head_res.resumable) || head_res.is_hls)) {
        return head_res;
    }
    ProbeResult get_res = do_single_probe(url, opts, false);
    if (get_res.ok) {
        if (get_res.total_size == 0 && head_res.ok && head_res.total_size > 0) {
            get_res.total_size = head_res.total_size;
        }
        if (get_res.suggested_filename.empty() && head_res.ok && !head_res.suggested_filename.empty()) {
            get_res.suggested_filename = head_res.suggested_filename;
        }
        if (get_res.etag.empty() && head_res.ok && !head_res.etag.empty()) {
            get_res.etag = head_res.etag;
        }
        if (get_res.last_modified.empty() && head_res.ok && !head_res.last_modified.empty()) {
            get_res.last_modified = head_res.last_modified;
        }
        return get_res;
    }
    return head_res.ok ? head_res : get_res;
}

bool HttpClient::get_bytes(const std::string& url, const HttpRequestOptions& opts,
                           std::string& out_body, size_t max_bytes,
                           std::string* out_final_url, std::string* out_content_type,
                           int* out_status, std::string* out_err) {
    out_body.clear();
    auto stream = open_range_stream(url, opts, false, 0, UINT64_MAX, out_err);
    if (!stream) return false;
    if (out_final_url) *out_final_url = stream->final_url();
    if (out_content_type) *out_content_type = stream->content_type();
    if (out_status) *out_status = stream->status_code();
    if (stream->status_code() < 200 || stream->status_code() >= 300) {
        if (out_err) *out_err = "HTTP status " + std::to_string(stream->status_code());
        return false;
    }

    std::vector<uint8_t> buf(32768);
    size_t got = 0;
    while (stream->read(buf.data(), buf.size(), got, out_err)) {
        if (got == 0) break;
        if (out_body.size() + got > max_bytes) {
            if (out_err) *out_err = "Response exceeded maximum size limit";
            return false;
        }
        out_body.append(reinterpret_cast<const char*>(buf.data()), got);
    }
    return true;
}

std::string HttpClient::resolve_url(const std::string& base_url, const std::string& rel_url) {
    std::string rel = trim_ascii(rel_url);
    if (rel.empty()) return base_url;
    if (is_http_url(rel)) return rel;

    // Extract scheme + authority from base_url (e.g. "https://example.com:8443")
    size_t scheme_end = base_url.find("://");
    if (scheme_end == std::string::npos) return rel;
    size_t auth_end = base_url.find('/', scheme_end + 3);
    std::string scheme = base_url.substr(0, scheme_end);
    std::string origin = (auth_end == std::string::npos) ? base_url : base_url.substr(0, auth_end);
    std::string base_path = (auth_end == std::string::npos) ? "/" : base_url.substr(auth_end);
    size_t q = base_path.find_first_of("?#");
    if (q != std::string::npos) base_path.resize(q);

    if (rel.rfind("//", 0) == 0) {
        return scheme + ":" + rel;
    }
    if (rel[0] == '/') {
        return origin + rel;
    }
    if (rel[0] == '?') {
        size_t bq = base_url.find('?');
        size_t bf = base_url.find('#');
        size_t cut = std::min(bq, bf);
        return (cut == std::string::npos ? base_url : base_url.substr(0, cut)) + rel;
    }

    // Relative path against base directory
    size_t last_sl = base_path.rfind('/');
    std::string dir = (last_sl == std::string::npos) ? "/" : base_path.substr(0, last_sl + 1);
    std::string combined = dir + rel;

    // Normalize "." and ".." segments while preserving query/fragment suffix
    std::string suffix;
    size_t suf_pos = combined.find_first_of("?#");
    if (suf_pos != std::string::npos) {
        suffix = combined.substr(suf_pos);
        combined.resize(suf_pos);
    }

    std::vector<std::string> parts;
    size_t i = 0;
    while (i < combined.size()) {
        while (i < combined.size() && combined[i] == '/') ++i;
        size_t j = combined.find('/', i);
        std::string seg = (j == std::string::npos) ? combined.substr(i) : combined.substr(i, j - i);
        if (seg == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!seg.empty() && seg != ".") {
            parts.push_back(std::move(seg));
        }
        if (j == std::string::npos) break;
        i = j + 1;
    }

    std::string norm_path = "/";
    for (size_t k = 0; k < parts.size(); ++k) {
        if (k > 0) norm_path.push_back('/');
        norm_path += parts[k];
    }
    if (!combined.empty() && combined.back() == '/' && norm_path.back() != '/') {
        norm_path.push_back('/');
    }
    return origin + norm_path + suffix;
}

} // namespace opendm
