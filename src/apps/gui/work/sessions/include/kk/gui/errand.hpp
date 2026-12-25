#pragma once
// A karkas command that a page of the window has done for itself, beside the chat (docs/adr/0103): `karkas shop ask ... --json`. It runs as
// a child of the window, what it says on the way is shown as it comes, and its answer is one line of JSON. One at a time: a new one ends
// the one before.
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace kk::gui {

class Errand {
 public:
  struct State {
    std::uint64_t count = 0;  // errands started so far; the rest is of the last one
    bool running = false;
    bool stopped = false;   // by stop()
    std::string progress;   // the last thing it said on the way
    std::string answer;     // the JSON it ended with
    std::string error;      // why there is none
    double seconds = 0;     // it runs, or took
  };

  // `cli`: the karkas executable (tests pass a fake one); `wake` redraws the window.
  Errand(std::filesystem::path root, std::filesystem::path cli, std::function<void()> wake);
  ~Errand();  // what runs is ended
  Errand(const Errand&) = delete;
  Errand& operator=(const Errand&) = delete;

  void start(const std::vector<std::string>& args);  // the arguments behind `karkas --project <root>`
  void stop();
  [[nodiscard]] State state() const;
  bool wait(std::chrono::milliseconds timeout);  // tests: until it has ended; false when it goes on

 private:
  struct Job {
    std::atomic<bool> stop{false}, over{false};
    std::thread thread;
  };
  void work(Job& job, std::uint64_t number, const std::vector<std::string>& args);
  void sweep(bool all);  // joins the threads of errands that are over; `all`: of the others too, once they are

  std::filesystem::path root_, cli_;
  std::function<void()> wake_;
  mutable std::mutex mu_;
  State state_;
  std::chrono::steady_clock::time_point began_;
  std::vector<std::unique_ptr<Job>> jobs_;  // the last one is the errand of state_
};

}  // namespace kk::gui
