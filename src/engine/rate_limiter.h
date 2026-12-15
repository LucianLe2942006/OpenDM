#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace opendm {

class RateLimiter {
public:
    explicit RateLimiter(uint64_t kbps = 0);

    void set_limit_kbps(uint64_t kbps);
    uint64_t limit_kbps() const;

    // Blocks until `bytes` tokens are available or `stop_flag` becomes true.
    // Returns false if aborted by `stop_flag`.
    bool acquire(size_t bytes, const std::atomic<bool>& stop_flag);

private:
    mutable std::mutex mu_;
    uint64_t bytes_per_sec_ = 0; // 0 = unlimited
    double tokens_ = 0.0;
    std::chrono::steady_clock::time_point last_refill_;
};

} // namespace opendm
