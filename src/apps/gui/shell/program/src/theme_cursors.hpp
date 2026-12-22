#pragma once
// Mouse cursors of the desktop's theme (cursors.hpp): the GLFW ones are the old X11 set when the cursor library cannot
// resolve the theme (its hand points to the upper right).
#include <GLFW/glfw3.h>
#include <imgui.h>

namespace kk::gui {

class ThemeCursors {
 public:
  ThemeCursors() = default;
  ~ThemeCursors() { destroy(); }
  ThemeCursors(const ThemeCursors&) = delete;
  ThemeCursors& operator=(const ThemeCursors&) = delete;

  // Loads the theme's cursors (size from XCURSOR_SIZE); when there are any, they replace the backend's.
  void load(ImGuiIO& io);
  // The cursor ImGui asks for, on every window of the desktop; nothing when it did not change.
  void apply(GLFWwindow* window, const ImGuiIO& io);
  // Before GLFW ends.
  void destroy();

 private:
  GLFWcursor* c_[ImGuiMouseCursor_COUNT] = {};
  ImGuiMouseCursor last_ = -2;
  int windows_ = 1;
  bool any_ = false;
};

}  // namespace kk::gui
