#include "kk/gui/brand.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "kk/gui/theme.hpp"

namespace kk::gui {

namespace {

// The six corner cubes of the frame, clockwise from the top; units: half of the logo's height.
constexpr std::array<ImVec2, 6> kCorners = {{{0.0f, -0.866f}, {0.811f, -0.514f}, {0.811f, 0.514f}, {0.0f, 0.866f}, {-0.811f, 0.514f}, {-0.811f, -0.514f}}};
constexpr std::array<ImVec2, 12> kK = {{{-0.335f, -0.43f}, {-0.18f, -0.43f}, {-0.18f, -0.055f}, {0.198f, -0.43f}, {0.395f, -0.43f}, {0.028f, -0.035f},
                                        {0.405f, 0.43f}, {0.205f, 0.43f}, {-0.078f, 0.09f}, {-0.18f, 0.195f}, {-0.18f, 0.43f}, {-0.335f, 0.43f}}};

}  // namespace

void draw_logo(ImDrawList* dl, ImVec2 c, float size, float work, float alpha) {
  const float r = size * 0.5f;
  auto at = [&](ImVec2 v) { return ImVec2(c.x + v.x * r, c.y + v.y * r); };
  auto col = [&](ImU32 k, float a) { return theme::with_alpha(k, a * alpha); };
  const ImU32 blue = IM_COL32(86, 138, 206, 255);
  const ImU32 cyan = IM_COL32(117, 184, 230, 255);  // the logo keeps its own colors in every palette
  const ImU32 steel = IM_COL32(104, 126, 155, 255);
  const float edge = std::max(1.0f, r * 0.028f);
  const float letter = std::max(1.3f, r * 0.062f);
  // The far edges, the frame and its glow.
  for (int i : {0, 2, 4}) dl->AddLine(c, at(kCorners[static_cast<std::size_t>(i)]), col(steel, 0.45f), edge * 0.8f);
  for (int i : {1, 3, 5}) dl->AddLine(c, at(kCorners[static_cast<std::size_t>(i)]), col(cyan, 0.75f), edge);
  for (std::size_t i = 0; i < 6; ++i) {
    const ImVec2 a = at(kCorners[i]), b = at(kCorners[(i + 1) % 6]);
    dl->AddLine(a, b, col(blue, 0.16f), edge * 4.0f);
    dl->AddLine(a, b, col(blue, 1.0f), edge);
  }
  if (work >= 0) {  // a light on its way around the frame, with a tail
    for (int k = 0; k < 10; ++k) {
      float f = std::fmod(work * 6.0f - static_cast<float>(k) * 0.06f + 6.0f, 6.0f);
      auto i = static_cast<std::size_t>(f) % 6;
      float t = f - std::floor(f);
      ImVec2 a = at(kCorners[i]), b = at(kCorners[(i + 1) % 6]);
      dl->AddCircleFilled(ImVec2(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t), std::max(1.2f, r * 0.07f) * (1.0f - static_cast<float>(k) * 0.07f),
                          col(theme::kText, 0.75f * (1.0f - static_cast<float>(k) / 10.0f)));
    }
  }
  // The cubes.
  const float q = r * 0.135f;
  for (const auto& k : kCorners) {
    const ImVec2 o = at(k);
    const std::array<ImVec2, 6> h = {{{o.x, o.y - q}, {o.x + q * 0.9f, o.y - q * 0.5f}, {o.x + q * 0.9f, o.y + q * 0.5f}, {o.x, o.y + q}, {o.x - q * 0.9f, o.y + q * 0.5f}, {o.x - q * 0.9f, o.y - q * 0.5f}}};
    dl->AddConvexPolyFilled(h.data(), 6, col(theme::kCardBg, 1.0f));
    dl->AddPolyline(h.data(), 6, col(steel, 1.0f), ImDrawFlags_Closed, std::max(1.0f, edge * 0.9f));
    if (q > 4) {  // the edges inside are readable only when large
      dl->AddLine(o, h[5], col(steel, 1.0f), edge * 0.8f);
      dl->AddLine(o, h[1], col(steel, 1.0f), edge * 0.8f);
      dl->AddLine(o, h[3], col(steel, 1.0f), edge * 0.8f);
    }
  }
  // The letter: a dark body, its glow and its bright outline.
  std::array<ImVec2, 12> k;
  for (std::size_t i = 0; i < k.size(); ++i) k[i] = at(kK[i]);
  dl->AddConcavePolyFilled(k.data(), static_cast<int>(k.size()), col(IM_COL32(33, 54, 70, 255), 0.95f));
  for (int g = 3; g >= 1; --g) dl->AddPolyline(k.data(), static_cast<int>(k.size()), col(cyan, 0.09f), ImDrawFlags_Closed, letter + r * 0.07f * static_cast<float>(g));
  dl->AddPolyline(k.data(), static_cast<int>(k.size()), col(cyan, 1.0f), ImDrawFlags_Closed, letter);
}

namespace {

struct V3 {
  float x, y, z;  // right, up, toward the viewer
};
struct Seen {
  ImVec2 p;
  float depth;  // larger = nearer
};

// Looking down on the corner of a cube: its outline is the hexagon of the logo.
constexpr float kTiltSin = 0.57735f, kTiltCos = 0.81650f;

Seen seen(V3 v, float sn, float cs) {
  const float x = v.x * cs + v.z * sn;
  const float z = v.z * cs - v.x * sn;
  return {ImVec2(x, -v.y * kTiltCos + z * kTiltSin), v.y * kTiltSin + z * kTiltCos};
}

// A small solid cube: the faces that look at the viewer.
void solid_cube(ImDrawList* dl, ImVec2 o, float h, float sn, float cs, ImU32 fill, ImU32 line, float width) {
  constexpr std::array<std::array<V3, 4>, 5> faces = {{{{{-1, 1, -1}, {1, 1, -1}, {1, 1, 1}, {-1, 1, 1}}},
                                                       {{{-1, 1, 1}, {1, 1, 1}, {1, -1, 1}, {-1, -1, 1}}},
                                                       {{{1, 1, 1}, {1, 1, -1}, {1, -1, -1}, {1, -1, 1}}},
                                                       {{{1, 1, -1}, {-1, 1, -1}, {-1, -1, -1}, {1, -1, -1}}},
                                                       {{{-1, 1, -1}, {-1, 1, 1}, {-1, -1, 1}, {-1, -1, -1}}}}};
  for (const auto& f : faces) {
    std::array<ImVec2, 4> q;
    float area = 0;
    for (std::size_t i = 0; i < 4; ++i) {
      const ImVec2 p = seen({f[i].x * h, f[i].y * h, f[i].z * h}, sn, cs).p;
      q[i] = ImVec2(o.x + p.x, o.y + p.y);
    }
    for (std::size_t i = 0; i < 4; ++i) area += q[i].x * q[(i + 1) % 4].y - q[(i + 1) % 4].x * q[i].y;
    if (area < 0.05f) continue;  // looks away, or is seen from its edge
    dl->AddConvexPolyFilled(q.data(), 4, fill);
    // Line by line: the corners of an outline grow spikes on a face that is nearly seen from its edge.
    for (std::size_t i = 0; i < 4; ++i) dl->AddLine(q[i], q[(i + 1) % 4], line, width);
  }
}

}  // namespace

void draw_cube(ImDrawList* dl, ImVec2 c, float size, float quarters, float alpha) {
  const float r = size * 0.5f;
  const float h = r * 0.53f;  // half of an edge
  const float q = h * 0.16f;  // the same of a corner cube
  const float a = (quarters + 0.5f) * 1.5707963f;
  const float sn = std::sin(a), cs = std::cos(a);
  const float width = std::max(1.0f, r * 0.028f);
  const ImU32 blue = IM_COL32(86, 138, 206, 255);
  const ImU32 steel = IM_COL32(104, 126, 155, 255);
  auto at = [&](ImVec2 p) { return ImVec2(c.x + p.x, c.y + p.y); };
  auto col = [&](ImU32 k, float f) { return theme::with_alpha(k, f * alpha); };

  // Corner cubes and edges from the far ones to the near ones.
  struct Item {
    float depth;
    V3 from, to;
    bool edge;
  };
  std::array<Item, 20> items{};
  std::size_t n = 0;
  auto corner = [&](int i) { return V3{(i & 1) != 0 ? h : -h, (i & 2) != 0 ? h : -h, (i & 4) != 0 ? h : -h}; };
  for (int i = 0; i < 8; ++i) {
    const V3 v = corner(i);
    items[n++] = {seen(v, sn, cs).depth, v, v, false};
    for (int bit : {1, 2, 4}) {
      if ((i & bit) != 0) continue;
      V3 f = v, t = corner(i | bit);
      // From the face of one corner cube to the face of the other.
      (bit == 1 ? f.x : bit == 2 ? f.y : f.z) += q;
      (bit == 1 ? t.x : bit == 2 ? t.y : t.z) -= q;
      items[n++] = {(seen(f, sn, cs).depth + seen(t, sn, cs).depth) * 0.5f, f, t, true};
    }
  }
  std::ranges::sort(items, {}, &Item::depth);
  for (const auto& it : items) {
    // As in the logo: the far edges dim steel, the outline blue, the near ones bright.
    const float front = std::clamp(it.depth / (h * 1.1547f), -1.0f, 1.0f);
    if (it.edge) {
      const ImU32 k = front < 0 ? theme::mix(blue, steel, -front) : theme::mix(blue, theme::kAccentSoft, front);
      const float strength = front < 0 ? 1.0f + front * 0.6f : 1.0f;
      const ImVec2 p0 = at(seen(it.from, sn, cs).p), p1 = at(seen(it.to, sn, cs).p);
      dl->AddLine(p0, p1, col(k, 0.16f * strength), width * 4.0f);
      dl->AddLine(p0, p1, col(k, strength), width);
    } else {
      solid_cube(dl, at(seen(it.from, sn, cs).p), q, sn, cs, col(theme::kCardBg, 1.0f), col(theme::mix(steel, theme::kAccentSoft, std::max(0.0f, front) * 0.5f), 0.75f + 0.25f * front), std::max(1.0f, width * 0.8f));
    }
  }
}

}  // namespace kk::gui
