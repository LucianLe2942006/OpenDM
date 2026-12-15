#include "rate_limiter.h"

#include <algorithm>
#include <thread>

namespace opendm {

RateLimiter::RateLimiter(uint64_t kbps)
    : bytes_per_sec_(kbps * 1024ULL),
      tokens_(0.0),
      last_refill_(std::chrono::steady_clock::now()) {}

void RateLimiter::set_limit_kbps(uint64_t kbps) {
    std::lock_guard<std::mutex> lk(mu_);
    bytes_per_sec_ = kbps * 1024ULL;
    tokens_ = std::min(static_cast<double>(bytes_per_sec_) * 0.1, 32768.0);
    last_refill_ = std::chrono::steady_clock::now();
}

uint64_t RateLimiter::limit_kbps() const {
    std::lock_guard<std::mutex> lk(mu_);
    return bytes_per_sec_ / 1024ULL;
}

bool RateLimiter::acquire(size_t bytes, const std::atomic<bool>& stop_flag) {
    if (bytes == 0) return !stop_flag.load(std::memory_order_relaxed);

    size_t remaining = bytes;
    while (remaining > 0) {
        if (stop_flag.load(std::memory_order_relaxed)) return false;

        int sleep_ms = 0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (bytes_per_sec_ == 0) return true;

            auto now = std::chrono::steady_clock::now();
            double elapsed = std::chrono::duration<double>(now - last_refill_).count();
            last_refill_ = now;

            double max_burst = std::max(static_cast<double>(bytes_per_sec_) * 0.25, 16384.0);
            tokens_ = std::min(max_burst, tokens_ + elapsed * static_cast<double>(bytes_per_sec_));

            double chunk = static_cast<double>(std::min<size_t>(remaining, 32768));
            if (tokens_ >= chunk) {
                tokens_ -= chunk;
                remaining -= static_cast<size_t>(chunk);
                continue;
            }
            if (tokens_ >= 1024.0) {
                size_t take = static_cast<size_t>(tokens_);
                take = std::min(take, remaining);
                tokens_ -= static_cast<double>(take);
                remaining -= take;
                continue;
            }
            double deficit = chunk - tokens_;
            sleep_ms = static_cast<int>((deficit / static_cast<double>(bytes_per_sec_)) * 1000.0) + 1;
            if (sleep_ms > 50) sleep_ms = 50;
            if (sleep_ms < 5) sleep_ms = 5;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(sleep_ms));
    }
    return !stop_flag.load(std::memory_order_relaxed);
}

} // namespace opendm
