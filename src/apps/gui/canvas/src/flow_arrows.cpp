#include "flow_arrows.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace kk::gui {

namespace {

constexpr float kCell = 256.0f;

std::int64_t cell(float x, float y) {
  auto cx = static_cast<std::int64_t>(std::floor(x / kCell));
  auto cy = static_cast<std::int64_t>(std::floor(y / kCell));
  return (cx << 32) ^ (cy & 0xffffffffLL);
}

}  // namespace

FlowArrows::FlowArrows(const Places& places) {
  for (const auto& [id, b] : places) {
    for (float y = std::floor(b.a.y / kCell) * kCell; y <= b.b.y; y += kCell) {
      for (float x = std::floor(b.a.x / kCell) * kCell; x <= b.b.x; x += kCell) grid_[cell(x, y)].push_back(&b);
    }
  }
}

bool FlowArrows::under_block(ImVec2 p) const {
  auto it = grid_.find(cell(p.x, p.y));
  if (it == grid_.end()) return false;
  return std::any_of(it->second.begin(), it->second.end(), [&](const Box* b) { return p.x > b->a.x && p.x < b->b.x && p.y > b->a.y && p.y < b->b.y; });
}

void FlowArrows::draw(ImDrawList* dl, const std::vector<Seg>& line, float f, ImU32 color, float size) const {
  if (line.empty()) return;
  const float x = std::clamp(f, 0.0f, 0.999f) * static_cast<float>(line.size());
  const auto piece = static_cast<std::size_t>(x);
  const float t = std::min(0.98f, x - static_cast<float>(piece));
  if (!under_block(point_at(line[piece], t))) draw(dl, line[piece], t, color, size);
}

void FlowArrows::draw(ImDrawList* dl, const Seg& piece, float t, ImU32 color, float size) {
  const ImVec2 p = point_at(piece, t);
  const ImVec2 ahead = point_at(piece, std::min(1.0f, t + 0.02f));
  const float len = std::hypot(ahead.x - p.x, ahead.y - p.y);
  if (len <= 0.0001f) return;
  const ImVec2 d((ahead.x - p.x) / len, (ahead.y - p.y) / len);
  const ImVec2 n(-d.y, d.x);
  dl->AddTriangleFilled(ImVec2(p.x + d.x * size, p.y + d.y * size),
                        ImVec2(p.x - d.x * size * 0.6f + n.x * size * 0.75f, p.y - d.y * size * 0.6f + n.y * size * 0.75f),
                        ImVec2(p.x - d.x * size * 0.6f - n.x * size * 0.75f, p.y - d.y * size * 0.6f - n.y * size * 0.75f), color);
}

}  // namespace kk::gui
