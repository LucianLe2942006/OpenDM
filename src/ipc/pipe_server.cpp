#include "pipe_server.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdint>
#include <cstring>

namespace opendm {

namespace {
constexpr uint32_t kMaxIpcFrameBytes = 4U * 1024U * 1024U;

bool read_exact(HANDLE h, void* dst, size_t n) {
    uint8_t* p = static_cast<uint8_t*>(dst);
    size_t got = 0;
    while (got < n) {
        DWORD chunk = 0;
        if (!ReadFile(h, p + got, static_cast<DWORD>(n - got), &chunk, nullptr) || chunk == 0) {
            return false;
        }
        got += chunk;
    }
    return true;
}

bool write_exact(HANDLE h, const void* src, size_t n) {
    const uint8_t* p = static_cast<const uint8_t*>(src);
    size_t sent = 0;
    while (sent < n) {
        DWORD chunk = 0;
        if (!WriteFile(h, p + sent, static_cast<DWORD>(n - sent), &chunk, nullptr) || chunk == 0) {
            return false;
        }
        sent += chunk;
    }
    return true;
}

bool read_framed(HANDLE h, std::string& out) {
    uint8_t len_buf[4]{};
    if (!read_exact(h, len_buf, 4)) return false;
    uint32_t len = static_cast<uint32_t>(len_buf[0]) |
                   (static_cast<uint32_t>(len_buf[1]) << 8) |
                   (static_cast<uint32_t>(len_buf[2]) << 16) |
                   (static_cast<uint32_t>(len_buf[3]) << 24);
    if (len == 0 || len > kMaxIpcFrameBytes) return false;
    out.resize(len);
    return read_exact(h, out.data(), len);
}

bool write_framed(HANDLE h, const std::string& msg) {
    if (msg.size() > kMaxIpcFrameBytes) return false;
    uint32_t len = static_cast<uint32_t>(msg.size());
    uint8_t len_buf[4] = {
        static_cast<uint8_t>(len & 0xFF),
        static_cast<uint8_t>((len >> 8) & 0xFF),
        static_cast<uint8_t>((len >> 16) & 0xFF),
        static_cast<uint8_t>((len >> 24) & 0xFF)
    };
    if (!write_exact(h, len_buf, 4)) return false;
    return len == 0 || write_exact(h, msg.data(), len);
}
} // namespace

PipeServer::PipeServer(RequestHandler handler, std::wstring pipe_name)
    : handler_(std::move(handler)), pipe_name_(std::move(pipe_name)) {}

PipeServer::~PipeServer() {
    stop();
}

bool PipeServer::start() {
    if (thread_.joinable()) return true;
    stop_flag_.store(false);
    thread_ = std::thread(&PipeServer::serve_loop, this);
    return true;
}

void PipeServer::stop() {
    if (stop_flag_.exchange(true)) return;
    // Poke the pipe so ConnectNamedPipe unblocks cleanly
    HANDLE h = CreateFileW(pipe_name_.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
    }
    if (thread_.joinable()) {
        thread_.join();
    }
}

void PipeServer::serve_loop() {
    while (!stop_flag_.load()) {
        HANDLE hPipe = CreateNamedPipeW(
            pipe_name_.c_str(),
            PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            PIPE_UNLIMITED_INSTANCES,
            65536,
            65536,
            0,
            nullptr);
        if (hPipe == INVALID_HANDLE_VALUE) {
            Sleep(100);
            continue;
        }

        BOOL connected = ConnectNamedPipe(hPipe, nullptr) ? TRUE : (GetLastError() == ERROR_PIPE_CONNECTED);
        if (!connected || stop_flag_.load()) {
            CloseHandle(hPipe);
            if (stop_flag_.load()) break;
            continue;
        }

        std::string req;
        if (read_framed(hPipe, req)) {
            std::string resp = handler_ ? handler_(req) : "{\"ok\":false,\"error\":\"no handler\"}";
            write_framed(hPipe, resp);
            FlushFileBuffers(hPipe);
        }
        DisconnectNamedPipe(hPipe);
        CloseHandle(hPipe);
    }
}

bool send_ipc_message(const std::string& json_request, std::string& json_response,
                      int timeout_ms, const std::wstring& pipe_name) {
    ULONGLONG start = GetTickCount64();
    HANDLE hPipe = INVALID_HANDLE_VALUE;
    while (true) {
        hPipe = CreateFileW(pipe_name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hPipe != INVALID_HANDLE_VALUE) break;
        DWORD err = GetLastError();
        if (err == ERROR_PIPE_BUSY) {
            WaitNamedPipeW(pipe_name.c_str(), 200);
        } else {
            Sleep(50);
        }
        if (static_cast<int>(GetTickCount64() - start) >= timeout_ms) {
            return false;
        }
    }

    bool ok = write_framed(hPipe, json_request) && read_framed(hPipe, json_response);
    CloseHandle(hPipe);
    return ok;
}

} // namespace opendm
