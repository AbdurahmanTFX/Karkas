// Threads beside the window: they are told to stop and waited for, but not for ever.
#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

#include "kk/gui/aside.hpp"

using namespace std::chrono_literals;
using kk::gui::Aside;

TEST_CASE("aside: the work is told to stop and waited for (T-0030)") {
  std::atomic<int> begun = 0, ended = 0;
  Aside aside;
  for (int i = 0; i < 3; ++i) {
    aside.start([&](const Aside::Stopped& stopped) {
      ++begun;
      while (!stopped()) std::this_thread::sleep_for(1ms);
      ++ended;
    });
  }
  while (begun < 3) std::this_thread::sleep_for(1ms);
  CHECK(aside.finish(10s));
  CHECK(ended == 3);
  aside.start([&](const Aside::Stopped&) { ++ended; });  // too late, nobody waits for it any more
  CHECK(aside.finish(10s));
  CHECK(ended == 3);
}

TEST_CASE("aside: work that does not listen keeps nobody waiting (T-0030)") {
  const auto go_on = std::make_shared<std::atomic<bool>>(true);
  Aside aside;
  aside.start([go_on](const Aside::Stopped&) {
    for (int i = 0; i < 3000 && *go_on; ++i) std::this_thread::sleep_for(1ms);
  });
  std::this_thread::sleep_for(20ms);
  const auto from = std::chrono::steady_clock::now();
  CHECK_FALSE(aside.finish(50ms));
  CHECK(std::chrono::steady_clock::now() - from < 1s);
  *go_on = false;
  CHECK(aside.finish(10s));
}
