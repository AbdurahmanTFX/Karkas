// A tick every two seconds and tea after three; the clock of the example jumps as far as run() says.
#include <cstdio>

#include "scheduler.hpp"

int main() {
  double now = 0;
  scheduler::Scheduler plan([&now] { return now; });
  const int tick = plan.every(2, [&now] { std::printf("%.0f s  tick\n", now); });
  plan.at(3, [&now] { std::printf("%.0f s  tea is ready\n", now); });
  plan.at(7, [&] {
    std::printf("%.0f s  no more ticks\n", now);
    plan.cancel(tick);
  });
  while (const auto wait = plan.run()) now += *wait;
}
