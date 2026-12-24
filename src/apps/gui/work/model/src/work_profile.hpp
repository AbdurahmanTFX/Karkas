#pragma once
// KARKAS_GUI_PROFILE=1: how long the parts of a work took, a line each time.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace kk::gui {

class WorkProfile {
 public:
  void start() {
    if (!on_) return;
    text_.clear();
    first_ = last_ = std::chrono::steady_clock::now();
  }
  void mark(const char* part) {
    if (!on_) return;
    const auto now = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(now - last_).count();
    last_ = now;
    if (ms < 0.1) return;
    char one[64];
    std::snprintf(one, sizeof one, " %s %.1f", part, ms);
    text_ += one;
  }
  void done(const std::string& what) {
    if (!on_) return;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - first_).count();
    std::fprintf(stderr, "karkas-gui: %s %.1f ms%s%s\n", what.c_str(), ms, text_.empty() ? "" : ":", text_.c_str());
  }

 private:
  bool on_ = std::getenv("KARKAS_GUI_PROFILE") != nullptr;
  std::chrono::steady_clock::time_point first_, last_;
  std::string text_;
};

}  // namespace kk::gui
