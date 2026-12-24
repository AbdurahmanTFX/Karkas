#pragma once
// KARKAS_GUI_PROFILE=1: the time of the parts of a frame of the schema, printed every 120 frames, and how long a level took to
// come.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <string>
#include <utility>

namespace kk::gui {

class FrameProfile {
 public:
  enum Part { kPrep, kFrames, kPlan, kBlocks, kLines, kArrows, kMenus, kEnd, kAfter, kParts };

  void start() {
    if (on_) t_ = std::chrono::steady_clock::now();
  }
  void mark(Part p) {
    if (!on_) return;
    auto now = std::chrono::steady_clock::now();
    sum_[p] += std::chrono::duration<double, std::milli>(now - t_).count();
    t_ = now;
  }
  // Another level is wanted than the one on the screen.
  void asked() {
    if (on_ && !std::exchange(waits_, true)) asked_ = std::chrono::steady_clock::now();
  }
  // It is there, as it stays.
  void shown(const std::string& level) {
    if (!std::exchange(waits_, false)) return;
    std::fprintf(stderr, "karkas-gui: level '%s' shown after %.0f ms\n", level.c_str(),
                 std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - asked_).count());
  }
  void frame_done() {
    if (!on_ || ++frames_ < 120) return;
    static constexpr const char* kNames[] = {"prep", "frames", "plan", "blocks", "lines", "arrows", "menus", "end", "after"};
    std::fprintf(stderr, "karkas-gui: draw_graph ms/frame:");
    for (int i = 0; i < kParts; ++i) std::fprintf(stderr, " %s %.2f", kNames[i], sum_[i] / frames_);
    std::fprintf(stderr, "\n");
    std::fill(std::begin(sum_), std::end(sum_), 0.0);
    frames_ = 0;
  }

 private:
  bool on_ = std::getenv("KARKAS_GUI_PROFILE") != nullptr;
  std::chrono::steady_clock::time_point t_, asked_;
  bool waits_ = false;
  double sum_[kParts] = {};
  int frames_ = 0;
};

}  // namespace kk::gui
