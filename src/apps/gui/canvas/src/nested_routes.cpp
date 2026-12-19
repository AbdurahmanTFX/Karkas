#include "nested_routes.hpp"

#include <cmath>
#include <functional>
#include <utility>

#include "kk/layout/layout.hpp"

namespace kk::gui {

namespace {

std::size_t picture(const Places& places, const std::vector<NestedRoutes::Ends>& lines) {
  std::size_t sig = 0x51ed;
  auto mix = [&](float v) {
    sig ^= std::hash<long long>{}(std::llround(static_cast<double>(v) * 4.0)) + 0x9e3779b97f4a7c15ULL + (sig << 6) + (sig >> 2);
  };
  for (const auto& l : lines) {
    for (const Socket* s : {&l.from, &l.to}) {
      for (float v : {s->c.x, s->c.y, s->dir.x, s->dir.y}) mix(v);
    }
  }
  for (const auto& [id, b] : places) {
    for (float v : {b.a.x, b.a.y, b.b.x, b.b.y}) mix(v);
  }
  return sig;
}

char side_of(ImVec2 d) { return std::fabs(d.x) >= std::fabs(d.y) ? (d.x > 0 ? 'R' : 'L') : (d.y > 0 ? 'B' : 'T'); }

bool close(ImVec2 a, ImVec2 b) { return std::hypot(a.x - b.x, a.y - b.y) < 1.0f; }

}  // namespace

void NestedRoutes::refresh(const Model& m, const Places& places, const std::vector<Ends>& lines) {
  const std::size_t sig = picture(places, lines);
  if (sig == sig_ || ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
  sig_ = sig;
  routes_.clear();
  std::vector<layout::Rect> blocks;
  for (const auto& [id, b] : places) blocks.push_back({b.a.x, b.a.y, b.b.x, b.b.y});
  std::vector<layout::Rect> frames;
  for (const auto& b : m.nested) {
    if (b.group) frames.push_back({b.x, b.y, b.x + b.w, b.y + b.h});
  }
  std::vector<layout::Wire> wires;
  for (const auto& l : lines) wires.push_back({{{l.from.c.x, l.from.c.y}, side_of(l.from.dir)}, {{l.to.c.x, l.to.c.y}, side_of(l.to.dir)}});
  const auto routes = layout::route_around(blocks, frames, wires);
  for (std::size_t i = 0; i < routes.size(); ++i) {
    if (routes[i].empty()) continue;
    std::vector<ImVec2> pts;
    for (const auto& p : routes[i]) pts.emplace_back(static_cast<float>(p.x), static_cast<float>(p.y));
    routes_[lines[i].key] = std::move(pts);
  }
}

const std::vector<ImVec2>* NestedRoutes::find(const std::string& key, ImVec2 a, ImVec2 b) const {
  auto it = routes_.find(key);
  return it != routes_.end() && close(it->second.front(), a) && close(it->second.back(), b) ? &it->second : nullptr;
}

}  // namespace kk::gui
