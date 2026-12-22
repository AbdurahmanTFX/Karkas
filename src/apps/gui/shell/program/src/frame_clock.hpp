#pragma once
// When the next frame is drawn (14.8): on events only, near 0% CPU while idle; ~30 fps while agents work (pulsing blocks),
// the display's rate while something moves (anim.hpp, ADR 0071). One extra frame after every event lets ImGui settle
// hovers and popups. On Wayland the program keeps the time between frames itself (docs/adr/0089).
#include <GLFW/glfw3.h>
#include <imgui.h>

#include "kk/gui/pace.hpp"

namespace kk::gui {

// A worker has something to show: the next wait ends (the wake of Worker and the start page).
void wake();

class FrameClock {
 public:
  // `headless`: a check with a frame count; `recording`: every frame goes out as fast as it is drawn.
  FrameClock(GLFWwindow* window, ImGuiIO& io, bool own_pace, bool headless, bool recording);

  // Waits for the next frame: `animate` while something of the program itself moves.
  void wait(bool animate);
  // The frame drawn goes out (the swap), and on Wayland the time to the next one passes.
  void show();
  // The recording of a demo ended: frames wait for events again.
  void stop_recording() { recording_ = false; }

 private:
  // Something to show since the last frame: input, a new size, a window to close, a result of a worker.
  bool news();

  GLFWwindow* window_;
  ImGuiIO& io_;
  const bool own_pace_;
  const bool headless_;
  bool recording_;
  FramePace pace_;
  int settle_ = 3;
  double shown_at_ = 0;      // when the last frame went out
  double lively_until_ = 0;  // own_pace: frames go on for a moment after news
  int last_w_ = 0;
  int last_h_ = 0;
};

}  // namespace kk::gui
