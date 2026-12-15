#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace opendm {

constexpr wchar_t kDefaultPipeName[] = L"\\\\.\\pipe\\OpenDM_IPC_v1";

class PipeServer {
public:
    using RequestHandler = std::function<std::string(const std::string& json_request)>;

    explicit PipeServer(RequestHandler handler, std::wstring pipe_name = kDefaultPipeName);
    ~PipeServer();

    PipeServer(const PipeServer&) = delete;
    PipeServer& operator=(const PipeServer&) = delete;

    bool start();
    void stop();

private:
    RequestHandler handler_;
    std::wstring pipe_name_;
    std::atomic<bool> stop_flag_{false};
    std::thread thread_;

    void serve_loop();
};

bool send_ipc_message(const std::string& json_request, std::string& json_response,
                      int timeout_ms = 2000, const std::wstring& pipe_name = kDefaultPipeName);

} // namespace opendm
