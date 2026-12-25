#include "retry.hpp"

#include <algorithm>
#include <chrono>
#include <random>
#include <thread>

namespace retry {

void sleep_seconds(double seconds) { std::this_thread::sleep_for(std::chrono::duration<double>(seconds)); }

double random_share() {
  static thread_local std::mt19937 source{std::random_device{}()};
  return std::uniform_real_distribution<double>(0, 1)(source);
}

Outcome retry(const std::function<Attempt()>& call, const Options& options) {
  double wait = options.first;
  for (int attempt = 1;; ++attempt) {
    const Attempt a = call();
    if (a.ok || a.final || attempt >= options.attempts) return {a.ok, attempt, a.ok ? "" : a.error};
    // At least half of the wait, the rest by chance: callers that failed together do not come back together.
    options.sleep(std::min(wait, options.longest) * (0.5 + options.chance() / 2));
    wait *= 2;
  }
}

}  // namespace retry
