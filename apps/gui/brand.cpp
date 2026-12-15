#include "brand.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "theme.hpp"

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
  const ImU32 cyan = theme::kAccentSoft;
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

}  // namespace kk::gui
