#include "kk/gui/aside.hpp"

#include <chrono>
#include <utility>

namespace kk::gui {

void Aside::start(std::function<void(const Stopped&)> work) {
  std::erase_if(going_, [](const std::future<void>& f) { return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
  going_.push_back(std::async(std::launch::async, [stop = stop_, work = std::move(work)] {
    const Stopped stopped = [&stop] { return stop->load(); };
    if (!stopped()) work(stopped);
  }));
}

bool Aside::finish(std::chrono::milliseconds most) {
  stop_->store(true);
  const auto until = std::chrono::steady_clock::now() + most;
  std::erase_if(going_, [&](const std::future<void>& f) { return f.wait_until(until) == std::future_status::ready; });
  return going_.empty();
}

Aside& program_aside() {
  static Aside one;
  return one;
}

}  // namespace kk::gui
