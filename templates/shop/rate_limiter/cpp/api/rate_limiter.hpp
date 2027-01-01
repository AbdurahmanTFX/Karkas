#pragma once
// Lets so many requests a second pass for each key (a token bucket) and says how long the others wait. No locks.
#include <cstddef>
#include <functional>
#include <string>
#include <unordered_map>

namespace rate_limiter {

using Clock = std::function<double()>;  // seconds

double steady_seconds();

class RateLimiter {
 public:
  // `rate` requests a second, `burst` at once after a rest. Throws std::invalid_argument when nobody would ever pass: rate 0, burst below 1.
  RateLimiter(double rate, double burst, Clock clock = steady_seconds);

  double take(const std::string& key);  // 0: go on; else the seconds to wait, and nothing was taken
  std::size_t size() const;             // keys that are known at the moment

 private:
  struct Bucket {
    double left;  // requests that may pass now
    double at;    // when that was counted
  };
  double left_of(const Bucket& b, double now) const;

  double rate_, burst_;
  Clock clock_;
  double sweep_at_;
  std::unordered_map<std::string, Bucket> buckets_;
};

}  // namespace rate_limiter
