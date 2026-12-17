#pragma once
// The size of a dialog on the work area of the window it opens in. Dialogs were sized in font units only: on a small
// window or a large scale the preview of a change (42 x 30 em) was taller than the window, and its buttons were off
// the screen while the dialog held the whole window (a modal dialog).
#include <imgui.h>

#include <algorithm>

namespace kk::gui {

// The share of the work area a dialog may take at most.
inline constexpr float kDialogShare = 0.94f;

// `want` capped to `share` of `work` on each axis; a zero axis stays zero (its content decides).
inline ImVec2 fit_dialog(ImVec2 want, ImVec2 work, float share = kDialogShare) {
  auto one = [&](float w, float room) { return w <= 0 ? 0.0f : std::min(w, std::max(1.0f, room * share)); };
  return {one(want.x, work.x), one(want.y, work.y)};
}

// Where a window of `size` at `pos` goes so it stays on `work` (top-left kept in when it is larger).
inline ImVec2 keep_on(ImVec2 pos, ImVec2 size, ImVec2 work_pos, ImVec2 work_size) {
  auto one = [](float p, float s, float wp, float ws) { return std::max(wp, std::min(p, wp + ws - s)); };
  return {one(pos.x, size.x, work_pos.x, work_size.x), one(pos.y, size.y, work_pos.y, work_size.y)};
}

}  // namespace kk::gui
