// A service is down from the third second to the ninth. One call a second, and nobody waits for it in vain.
#include <cstdio>

#include "circuit_breaker.hpp"

int main() {
  int now = 0;
  circuit_breaker::CircuitBreaker breaker(2, 3, [&now] { return static_cast<double>(now); });
  for (; now < 12; ++now) {
    if (!breaker.allow()) {
      std::printf("%2d s  not called\n", now);
    } else if (now >= 3 && now < 9) {
      breaker.failure();
      std::printf("%2d s  called, it failed\n", now);
    } else {
      breaker.success();
      std::printf("%2d s  called, it works\n", now);
    }
  }
}
