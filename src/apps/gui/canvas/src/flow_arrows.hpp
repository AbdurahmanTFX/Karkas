#pragma once
// The arrows on the lines of the schema: where each flows. Lines pass under blocks and the arrows are drawn over them, so none
// is drawn where a block covers its line.
#include <imgui.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "line_shapes.hpp"
#include "places.hpp"

namespace kk::gui {

class FlowArrows {
 public:
  explicit FlowArrows(const Places& places);  // used while they are the places of this frame

  // An arrow `f` (0..1) of the way along a line.
  void draw(ImDrawList* dl, const std::vector<Seg>& line, float f, ImU32 color, float size) const;
  static void draw(ImDrawList* dl, const Seg& piece, float t, ImU32 color, float size);

 private:
  [[nodiscard]] bool under_block(ImVec2 p) const;

  std::unordered_map<std::int64_t, std::vector<const Box*>> grid_;  // the blocks by cells, to find quickly what covers a point
};

}  // namespace kk::gui
