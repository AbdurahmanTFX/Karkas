#include "drop_spot.hpp"

#include <algorithm>

#include "kk/gui/free_spot.hpp"
#include "kk/project/schema.hpp"

namespace kk::gui {

ImVec2 free_place(const std::vector<DropBox>& blocks, ImVec2 center, ImVec2 size, const Box& view) {
  std::vector<CanvasBox> taken;
  for (const auto& b : blocks) taken.push_back({b.box.a, b.box.b});
  const ImVec2 seen = free_spot(center, size, taken, {view.a, view.b}, 40);
  const CanvasBox there{seen, ImVec2(seen.x + size.x, seen.y + size.y)};
  if (std::ranges::none_of(taken, [&](const auto& t) { return overlaps(there, t, 0); })) return seen;
  const float reach = 4000;  // farther than any place between blocks that is still worth it
  return free_spot(center, size, taken, {ImVec2(center.x - reach, center.y - reach), ImVec2(center.x + reach, center.y + reach)}, 40);
}

DropSpot drop_spot(const std::vector<DropBox>& blocks, const std::string& level, const std::string& frame, ImVec2 mouse, ImVec2 size, const Box& view) {
  DropSpot out;
  out.into = frame.empty() ? level : frame;
  ImVec2 center = mouse;
  if (const auto under = std::ranges::find_if(blocks, [&](const auto& b) { return b.box.holds(mouse); }); under != blocks.end()) {
    out.unit = under->id;
    if (under->group) {
      out.into = under->id;
      out.here = false;
      return out;
    }
    out.user = under->id;
    out.into = project::parent_id(under->id);
    center = ImVec2(under->box.b.x + size.x * 0.9f, under->box.c().y);
  }
  out.at = free_place(blocks, center, size, view);
  return out;
}

}  // namespace kk::gui
