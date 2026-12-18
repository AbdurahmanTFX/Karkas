#pragma once
// The size the compositor gives a window of the desktop (docs/adr/0089, T-0008).
#include <imgui.h>

namespace kk::gui {

// `real` is the size the window of `vp` has on the desktop, asked before ImGui::NewFrame(). When it is not the one ImGui
// knows, ImGui is told to take it. Its GLFW backend leaves out a new size that comes within a frame of one ImGui asked
// for, and a tiling compositor answers the first one at once with its own: the tile then never filled its window.
// True when the size was another one.
inline bool take_desktop_size(ImGuiViewport& vp, ImVec2 real) {
  if (real.x < 1 || real.y < 1) return false;  // being made or hidden
  if (real.x == vp.Size.x && real.y == vp.Size.y) return false;
  vp.PlatformRequestResize = true;
  return true;
}

}  // namespace kk::gui
