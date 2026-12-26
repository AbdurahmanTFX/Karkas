// Two requests a second, three at once after a rest. Ann floods, Bob does not notice.
#include <cstdio>
#include <utility>

#include "rate_limiter.hpp"

int main() {
  double now = 0;
  rate_limiter::RateLimiter limiter(2, 3, [&now] { return now; });
  const std::pair<double, const char*> requests[] = {{0, "ann"}, {0, "ann"}, {0, "ann"}, {0, "ann"}, {0, "bob"}, {0.25, "ann"}, {0.5, "ann"}};
  for (const auto& [at, key] : requests) {
    now = at;
    const double wait = limiter.take(key);
    if (wait == 0) std::printf("%4g s  %s  passes\n", at, key);
    else std::printf("%4g s  %s  waits %.2f s\n", at, key, wait);
  }
  std::printf("keys known: %zu\n", limiter.size());
}
