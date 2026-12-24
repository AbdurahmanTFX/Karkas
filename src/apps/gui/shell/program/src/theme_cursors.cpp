#include "theme_cursors.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#include "kk/gui/cursors.hpp"
#include "kk/gui/viewports.hpp"

namespace kk::gui {

void ThemeCursors::destroy() {
  for (auto*& c : c_) {
    if (c != nullptr) glfwDestroyCursor(c);
    c = nullptr;
  }
}

void ThemeCursors::load(ImGuiIO& io) {
  int size = 24;
  if (const char* s = std::getenv("XCURSOR_SIZE"); s != nullptr && std::atoi(s) > 0) size = std::clamp(std::atoi(s), 8, 256);
  auto make = [&](ImGuiMouseCursor i, std::vector<std::string> names, int standard) {
    if (auto img = load_theme_cursor(names, size)) {
      GLFWimage gi{img->width, img->height, img->rgba.data()};
      c_[i] = glfwCreateCursor(&gi, img->xhot, img->yhot);
      any_ = any_ || c_[i] != nullptr;
    }
    if (c_[i] == nullptr && standard != 0) c_[i] = glfwCreateStandardCursor(standard);
  };
  make(ImGuiMouseCursor_Arrow, {"default", "left_ptr", "arrow"}, GLFW_ARROW_CURSOR);
  make(ImGuiMouseCursor_TextInput, {"text", "xterm", "ibeam"}, GLFW_IBEAM_CURSOR);
  make(ImGuiMouseCursor_ResizeAll, {"all-scroll", "move", "fleur", "size_all"}, GLFW_RESIZE_ALL_CURSOR);
  make(ImGuiMouseCursor_ResizeNS, {"ns-resize", "row-resize", "sb_v_double_arrow", "size_ver", "v_double_arrow"}, GLFW_RESIZE_NS_CURSOR);
  make(ImGuiMouseCursor_ResizeEW, {"ew-resize", "col-resize", "sb_h_double_arrow", "size_hor", "h_double_arrow"}, GLFW_RESIZE_EW_CURSOR);
  make(ImGuiMouseCursor_ResizeNESW, {"nesw-resize", "fd_double_arrow", "size_bdiag"}, GLFW_RESIZE_NESW_CURSOR);
  make(ImGuiMouseCursor_ResizeNWSE, {"nwse-resize", "bd_double_arrow", "size_fdiag"}, GLFW_RESIZE_NWSE_CURSOR);
  make(ImGuiMouseCursor_Hand, {"pointer", "hand2", "pointing_hand", "hand1", "hand"}, GLFW_POINTING_HAND_CURSOR);
  make(ImGuiMouseCursor_Wait, {"wait", "watch"}, 0);
  make(ImGuiMouseCursor_Progress, {"progress", "left_ptr_watch", "half-busy"}, 0);
  // Over a button that is off: the arrow with a small sign at its side. The theme's "not-allowed" is a disc with
  // its middle at the mouse: it covers the whole icon of a tool, and the arrow is gone.
  make(ImGuiMouseCursor_NotAllowed, {"no-drop", "not-allowed", "crossed_circle", "forbidden"}, GLFW_NOT_ALLOWED_CURSOR);
  // The theme's cursors replace the backend's (which would set its own every frame).
  if (any_) io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
}

void ThemeCursors::apply(GLFWwindow* window, const ImGuiIO& io) {
  if (!any_) return;
  ImGuiMouseCursor cur = ImGui::GetMouseCursor();
  if (io.MouseDrawCursor || cur == ImGuiMouseCursor_None) {
    if (last_ != -1) glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_HIDDEN);
    last_ = -1;
    return;
  }
  int windows = ImGui::GetPlatformIO().Viewports.Size;
  if (cur == last_ && windows == windows_) return;
  if (last_ == -1) glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
  GLFWcursor* c = cur >= 0 && cur < ImGuiMouseCursor_COUNT ? c_[cur] : nullptr;
  // Every window of the desktop (the tiles sent out) shows the same cursor.
  viewports::set_cursor_everywhere(c != nullptr ? c : c_[ImGuiMouseCursor_Arrow]);
  glfwSetCursor(window, c != nullptr ? c : c_[ImGuiMouseCursor_Arrow]);
  last_ = cur;
  windows_ = windows;
}

}  // namespace kk::gui
