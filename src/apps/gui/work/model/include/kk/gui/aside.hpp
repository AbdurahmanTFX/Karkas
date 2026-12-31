#pragma once
// Work on threads of its own beside the window: a look for AIs, a check of a project nobody has opened. Whoever starts it waits for it before
// the program ends: a thread that outlives the program reads what is gone by then (T-0030).
#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <vector>

namespace kk::gui {

class Aside {
 public:
  using Stopped = std::function<bool()>;  // asked by the work now and then: yes, nobody waits for its answer any more

  Aside() = default;
  ~Aside() { finish(); }
  Aside(const Aside&) = delete;
  Aside& operator=(const Aside&) = delete;

  void start(std::function<void(const Stopped&)> work);
  // All are told to stop, and waited for: so long at most. True: none of them works any more. False: one does not listen; whoever ends the
  // program then ends it at once (std::_Exit), or the end of this waits for it after all.
  bool finish(std::chrono::milliseconds most = std::chrono::hours(24));

 private:
  std::shared_ptr<std::atomic<bool>> stop_ = std::make_shared<std::atomic<bool>>(false);
  std::vector<std::future<void>> going_;
};

// For work that may outlive the page that asked for it; the program finishes it when its window is gone. Used by the thread of the window alone.
Aside& program_aside();

}  // namespace kk::gui
