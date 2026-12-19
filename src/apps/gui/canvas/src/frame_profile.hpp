#pragma once
// KARKAS_GUI_PROFILE=1: the time of the parts of a frame of the schema, printed every 120 frames.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iterator>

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
  std::chrono::steady_clock::time_point t_;
  double sum_[kParts] = {};
  int frames_ = 0;
};

}  // namespace kk::gui
