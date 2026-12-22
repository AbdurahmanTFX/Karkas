#include "frame_clock.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>

#include "kk/gui/anim.hpp"
#include "kk/gui/viewports.hpp"

namespace kk::gui {

namespace {

std::atomic<bool> g_news{false};  // a worker has something to show (wake)

// The rate of the fastest display, 0 when none says it.
double display_rate() {
  int n = 0;
  GLFWmonitor** monitors = glfwGetMonitors(&n);
  int hz = 0;
  for (int i = 0; i < n; ++i) {
    if (const GLFWvidmode* mode = glfwGetVideoMode(monitors[i]); mode != nullptr) hz = std::max(hz, mode->refreshRate);
  }
  return hz;
}

}  // namespace

void wake() {
  g_news = true;
  glfwPostEmptyEvent();
}

FrameClock::FrameClock(GLFWwindow* window, ImGuiIO& io, bool own_pace, bool headless, bool recording)
    : window_(window), io_(io), own_pace_(own_pace), headless_(headless), recording_(recording), pace_(own_pace ? display_rate() : 0) {}

bool FrameClock::news() {
  int w = 0;
  int h = 0;
  glfwGetFramebufferSize(window_, &w, &h);
  bool any = g_news.exchange(false) || w != last_w_ || h != last_h_ || glfwWindowShouldClose(window_) != 0 ||
             ImGui::GetCurrentContext()->InputEventsQueue.Size > 0;
  last_w_ = w;
  last_h_ = h;
  any = viewports::take_desktop_sizes() || any;
  for (const ImGuiViewport* vp : ImGui::GetPlatformIO().Viewports) any = any || vp->PlatformRequestClose || vp->PlatformRequestMove || vp->PlatformRequestResize;
  return any;
}

void FrameClock::wait(bool animate) {
  if (recording_) {
    glfwPollEvents();  // frame by frame, as fast as they are drawn: the clock is the frame count
  } else if (headless_) {
    glfwWaitEventsTimeout(0.05);
  } else if (anim::running()) {
    // Something moves: the next frame at the display's rate, which the swap or show() keeps.
    if (own_pace_) glfwPollEvents();
    else glfwWaitEventsTimeout(0.004);
    settle_ = 2;
  } else if (animate) {
    glfwWaitEventsTimeout(0.033);
  } else if (settle_ > 0) {
    --settle_;
    glfwPollEvents();
  } else if (own_pace_) {
    for (bool draw = false; !draw;) {
      // For a moment after news a tooltip may come up with its delay; a text field has a caret that blinks.
      const double from = glfwGetTime();
      const double most = from < lively_until_ ? 0.033 : io_.WantTextInput ? 0.2 : 0;
      if (most > 0) glfwWaitEventsTimeout(most);
      else glfwWaitEvents();
      const double now = glfwGetTime();
      const bool fresh = news();
      if (fresh) lively_until_ = now + 0.7;
      draw = worth_a_frame(fresh, now - shown_at_);
      settle_ = draw ? 2 : 0;
      draw = draw || (most > 0 && now - from >= most * 0.9);
    }
  } else {
    glfwWaitEvents();
    settle_ = 2;
  }
}

void FrameClock::show() {
  glfwSwapBuffers(window_);
  if (!own_pace_ || headless_) return;
  if (const double s = pace_.after_frame(glfwGetTime()); s > 0) std::this_thread::sleep_for(std::chrono::duration<double>(s));
  shown_at_ = glfwGetTime();
}

}  // namespace kk::gui
