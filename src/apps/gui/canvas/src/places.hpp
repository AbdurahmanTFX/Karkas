#pragma once
// Where the blocks of the level lie in this frame, and which side of a block a line takes (ADR 0021).
#include <imgui.h>

#include <map>
#include <string>
#include <unordered_map>
#include <utility>

namespace kk::gui {

struct Box {
  ImVec2 a, b;
  [[nodiscard]] ImVec2 c() const { return ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f); }
  [[nodiscard]] bool holds(ImVec2 p) const { return p.x >= a.x && p.x < b.x && p.y >= a.y && p.y < b.y; }
};

// By unit, "ghost:<id>" for a block a change adds. A line leaves a block on the side that faces the other end: side by side →
// left/right, one above the other → top/bottom. Ports keep their rows and move to the left or right column by the side most
// of their lines go to; the block's own in/out points can sit on any side.
struct Places : std::unordered_map<std::string, Box> {
  [[nodiscard]] std::pair<char, char> sides(const std::string& a, const std::string& b, bool rows_only) const;
  // The side of a block that faces a point (a bent line leaves toward its first bend).
  [[nodiscard]] char side_toward(const std::string& unit, ImVec2 p, bool rows_only) const;
  // The frame of a line's bends: the centers of its two blocks.
  bool centers(const std::string& a, const std::string& b, ImVec2* ca, ImVec2* cb) const;
};

}  // namespace kk::gui
