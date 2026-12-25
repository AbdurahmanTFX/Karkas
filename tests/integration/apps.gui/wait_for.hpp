#pragma once
// The model that says what is waited for; the worker thread makes them.
#include <chrono>
#include <functional>
#include <memory>
#include <thread>

#include "kk/gui/worker.hpp"

namespace kk::test {

inline std::shared_ptr<const gui::Model> wait_for(const gui::Worker& w, const std::function<bool(const gui::Model&)>& ready,
                                                  std::chrono::seconds most = std::chrono::seconds(30)) {
  const auto end = std::chrono::steady_clock::now() + most;
  while (std::chrono::steady_clock::now() < end) {
    if (auto m = w.model(); m && ready(*m)) return m;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return nullptr;
}

}  // namespace kk::test
