#pragma once
// Stops calling a service that fails and tries it again with one call after a pause. No locks.
#include <functional>

namespace circuit_breaker {

using Clock = std::function<double()>;  // seconds

double steady_seconds();

class CircuitBreaker {
 public:
  // After `failures` in a row calls are refused for `pause` seconds.
  CircuitBreaker(int failures, double pause, Clock clock = steady_seconds);

  bool allow();    // false: do not call now
  void success();  // of a call that was allowed
  void failure();

 private:
  int limit_;
  double pause_;
  Clock clock_;
  int failed_ = 0;        // in a row
  double next_try_ = 0;
};

}  // namespace circuit_breaker
