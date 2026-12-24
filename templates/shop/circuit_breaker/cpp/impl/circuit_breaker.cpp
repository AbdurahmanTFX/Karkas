#include "circuit_breaker.hpp"

#include <chrono>
#include <utility>

namespace circuit_breaker {

double steady_seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

CircuitBreaker::CircuitBreaker(int failures, double pause, Clock clock) : limit_(failures), pause_(pause), clock_(std::move(clock)) {}

bool CircuitBreaker::allow() {
  if (failed_ < limit_) return true;
  const double now = clock_();
  if (now < next_try_) return false;
  next_try_ = now + pause_;  // when the trial never answers another one follows after the same pause
  return true;
}

void CircuitBreaker::success() { failed_ = 0; }

void CircuitBreaker::failure() {
  failed_ += 1;
  if (failed_ >= limit_) next_try_ = clock_() + pause_;
}

}  // namespace circuit_breaker
