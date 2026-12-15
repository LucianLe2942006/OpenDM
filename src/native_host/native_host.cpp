#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <cstdint>
#include <fcntl.h>
#include <io.h>
#include <string>

#include "../ipc/pipe_server.h"

namespace {

constexpr uint32_t kMaxMsgBytes = 4U * 1024U * 1024U;

bool read_native_msg(std::string& out) {
    uint8_t hdr[4]{};
    if (std::fread(hdr, 1, 4, stdin) != 4) return false;
    uint32_t len = static_cast<uint32_t>(hdr[0]) |
                   (static_cast<uint32_t>(hdr[1]) << 8) |
                   (static_cast<uint32_t>(hdr[2]) << 16) |
                   (static_cast<uint32_t>(hdr[3]) << 24);
    if (len == 0 || len > kMaxMsgBytes) return false;
    out.resize(len);
    size_t got = 0;
    while (got < len) {
        size_t n = std::fread(out.data() + got, 1, len - got, stdin);
        if (n == 0) return false;
        got += n;
    }
    return true;
}

void write_native_msg(const std::string& msg) {
    uint32_t len = static_cast<uint32_t>(msg.size());
    uint8_t hdr[4] = {
        static_cast<uint8_t>(len & 0xFF),
        static_cast<uint8_t>((len >> 8) & 0xFF),
        static_cast<uint8_t>((len >> 16) & 0xFF),
        static_cast<uint8_t>((len >> 24) & 0xFF)
    };
    std::fwrite(hdr, 1, 4, stdout);
    if (len > 0) {
        std::fwrite(msg.data(), 1, len, stdout);
    }
    std::fflush(stdout);
}

bool launch_opendm_minimized() {
    wchar_t path[MAX_PATH * 2]{};
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
    if (n == 0) return false;
    std::wstring exe_dir(path, n);
    size_t slash = exe_dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) exe_dir.resize(slash);
    std::wstring app_exe = exe_dir + L"\\OpenDM.exe";
    if (GetFileAttributesW(app_exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }

    std::wstring cmd = L"\"" + app_exe + L"\" --minimized";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(app_exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, exe_dir.c_str(), &si, &pi)) {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

std::wstring get_target_pipe_name() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"OPENDM_IPC_PIPE", buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::wstring custom(buf, n);
        if (custom.rfind(L"\\\\.\\pipe\\OpenDM_", 0) == 0) {
            return custom;
        }
    }
    return std::wstring(opendm::kDefaultPipeName);
}

} // namespace

int main() {
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);

    const std::wstring pipe_name = get_target_pipe_name();
    std::string req;
    while (read_native_msg(req)) {
        std::string resp;
        if (!opendm::send_ipc_message(req, resp, 600, pipe_name)) {
            if (launch_opendm_minimized()) {
                opendm::send_ipc_message(req, resp, 5000, pipe_name);
            }
        }
        if (resp.empty()) {
            resp = "{\"ok\":false,\"error\":\"OpenDM desktop app is not reachable\"}";
        }
        write_native_msg(resp);
    }
    return 0;
}
