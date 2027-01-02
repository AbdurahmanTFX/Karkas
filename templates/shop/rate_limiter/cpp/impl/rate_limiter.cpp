#include "rate_limiter.hpp"

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <utility>

namespace rate_limiter {

namespace {

constexpr double kRounding = 1e-9;

}  // namespace

double steady_seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

RateLimiter::RateLimiter(double rate, double burst, Clock clock) : rate_(rate), burst_(burst), clock_(std::move(clock)), sweep_at_(clock_() + burst / rate) {
  if (!(rate > 0 && burst >= 1 - kRounding)) throw std::invalid_argument("rate is more than 0 and burst at least 1");  // nobody would ever pass
}

double RateLimiter::take(const std::string& key) {
  const double now = clock_();
  if (now >= sweep_at_) {  // a key whose bucket is full again is like one that never came
    std::erase_if(buckets_, [&](const auto& b) { return left_of(b.second, now) >= burst_; });
    sweep_at_ = now + burst_ / rate_;
  }
  auto& bucket = buckets_.try_emplace(key, Bucket{burst_, now}).first->second;
  bucket = {left_of(bucket, now), now};
  if (bucket.left < 1 - kRounding) return (1 - bucket.left) / rate_;
  bucket.left -= 1;
  return 0;
}

std::size_t RateLimiter::size() const { return buckets_.size(); }

double RateLimiter::left_of(const Bucket& b, double now) const { return std::min(burst_, b.left + (now - b.at) * rate_); }

}  // namespace rate_limiter
