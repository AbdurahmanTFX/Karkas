#pragma once
// Where a new block of the sketch goes: the middle of the view was taken as it is, and a block added there landed on
// top of a block of the schema (and under it). Now: the place nearest the middle where it covers no block, inside the
// view; the middle when the view has no such place.
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace kk::gui {

struct CanvasBox {
  ImVec2 min, max;
};

// The two boxes come closer than `gap` (or overlap).
inline bool overlaps(const CanvasBox& a, const CanvasBox& b, float gap) {
  return a.min.x < b.max.x + gap && b.min.x < a.max.x + gap && a.min.y < b.max.y + gap && b.min.y < a.max.y + gap;
}

// The top-left of a box of `size` near `center` that keeps a gap of `step` / 2 from each of `taken` and stays in
// `view`; tried on a grid of `step` in rings around the center.
inline ImVec2 free_spot(ImVec2 center, ImVec2 size, const std::vector<CanvasBox>& taken, const CanvasBox& view, float step) {
  const ImVec2 middle(center.x - size.x * 0.5f, center.y - size.y * 0.5f);
  auto fits = [&](ImVec2 p) {
    const CanvasBox b{p, ImVec2(p.x + size.x, p.y + size.y)};
    if (b.min.x < view.min.x || b.min.y < view.min.y || b.max.x > view.max.x || b.max.y > view.max.y) return false;
    for (const auto& t : taken) {
      if (overlaps(b, t, step * 0.5f)) return false;
    }
    return true;
  };
  if (fits(middle)) return middle;
  const float reach = std::max(view.max.x - view.min.x, view.max.y - view.min.y);
  const int rings = step > 0 ? static_cast<int>(std::ceil(reach / step)) : 0;
  for (int r = 1; r <= rings; ++r) {
    // The ring's places, nearest to the middle first.
    ImVec2 best;
    float best_d = -1;
    for (int i = -r; i <= r; ++i) {
      for (int j = -r; j <= r; ++j) {
        if (std::abs(i) != r && std::abs(j) != r) continue;
        const ImVec2 p(middle.x + static_cast<float>(i) * step, middle.y + static_cast<float>(j) * step);
        const float d = std::hypot(p.x - middle.x, p.y - middle.y);
        if ((best_d < 0 || d < best_d) && fits(p)) {
          best = p;
          best_d = d;
        }
      }
    }
    if (best_d >= 0) return best;
  }
  return middle;
}

}  // namespace kk::gui
