#include "kk/gui/folder_map.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

#include "kk/gui/i18n.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "node_text.hpp"

namespace kk::gui {

namespace {

// How far the worst tile of a row is from a square.
float worst(float smallest, float largest, float sum, float side) { return std::max(side * side * largest / (sum * sum), sum * sum / (side * side * smallest)); }

}  // namespace

std::vector<CanvasBox> folder_tiles(const std::vector<double>& sizes, CanvasBox area) {
  std::vector<CanvasBox> out(sizes.size(), CanvasBox{area.min, area.min});
  const float whole = std::max(0.0f, area.max.x - area.min.x) * std::max(0.0f, area.max.y - area.min.y);
  if (sizes.empty() || whole <= 0) return out;
  const double most = std::max(1.0, std::ranges::max(sizes));
  std::vector<float> parts(sizes.size());  // of the area
  std::ranges::transform(sizes, parts.begin(), [&](double s) { return static_cast<float>(std::max(s, most / 400)); });
  const float sum = std::accumulate(parts.begin(), parts.end(), 0.0f);
  for (auto& p : parts) p *= whole / sum;
  std::vector<std::size_t> order(sizes.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return parts[a] > parts[b]; });
  // Rows along the shorter side of what is left, each as long as its tiles come nearer to squares.
  auto left = area;
  for (std::size_t from = 0; from < order.size();) {
    const float w = left.max.x - left.min.x;
    const float h = left.max.y - left.min.y;
    const float side = std::max(1.0f, std::min(w, h));
    float row = parts[order[from]];
    std::size_t to = from + 1;
    while (to < order.size()) {
      const float next = parts[order[to]];
      const float first = parts[order[from]];
      if (worst(next, first, row + next, side) > worst(parts[order[to - 1]], first, row, side)) break;
      row += next;
      ++to;
    }
    const bool last = to == order.size();
    const float thick = last ? std::max(w, h) : row / side;
    float at = w >= h ? left.min.y : left.min.x;
    for (std::size_t i = from; i < to; ++i) {
      const float end = i + 1 == to ? (w >= h ? left.max.y : left.max.x) : at + side * parts[order[i]] / row;
      out[order[i]] = w >= h ? CanvasBox{{left.min.x, at}, {left.min.x + thick, end}} : CanvasBox{{at, left.min.y}, {end, left.min.y + thick}};
      at = end;
    }
    (w >= h ? left.min.x : left.min.y) += thick;
    from = to;
  }
  return out;
}

void draw_folder_map(const BoxView& box, CanvasBox area) {
  std::vector<double> sizes;
  for (const auto& f : box.folders) sizes.push_back(f.lines);
  const auto tiles = folder_tiles(sizes, area);
  auto* dl = ImGui::GetWindowDrawList();
  const float line = ImGui::GetTextLineHeightWithSpacing();
  const float pad = line * 0.4f;
  const auto numbers = [](const analysis::FolderRow& f) { return fmt::format(fmt::runtime(tr("files: {}, lines: {}")), f.files, f.lines); };
  for (std::size_t i = 0; i < tiles.size(); ++i) {
    const auto& f = box.folders[i];
    const ImVec2 a(tiles[i].min.x + 1.5f, tiles[i].min.y + 1.5f);
    const ImVec2 b(tiles[i].max.x - 1.5f, tiles[i].max.y - 1.5f);
    if (b.x <= a.x || b.y <= a.y) continue;
    const bool hot = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(a, b);
    const std::string name = f.path.empty() ? "./" : f.path;
    dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::mix(theme::kCardBg, theme::kTextMuted, hot ? 0.2f : 0.1f))), ImGui::GetStyle().FrameRounding);
    const float width = b.x - a.x - 2 * pad;
    if (width > line * 2 && b.y - a.y > line + pad) {
      dl->AddText(ImVec2(a.x + pad, a.y + pad * 0.6f), ImGui::GetColorU32(theme::col(theme::kText)), fit(name, width).c_str());
      auto said = numbers(f);
      if (ImGui::CalcTextSize(said.c_str()).x > width) said = fmt::format(fmt::runtime(tr("lines: {}")), f.lines);
      const bool fits = b.y - a.y > 2 * line + pad && ImGui::CalcTextSize(said.c_str()).x <= width;  // half a number is none
      if (fits) dl->AddText(ImVec2(a.x + pad, a.y + pad * 0.6f + line), ImGui::GetColorU32(theme::col(theme::kTextMuted)), said.c_str());
    }
    if (hot) ImGui::SetTooltip("%s", (name + (f.itself ? std::string(" (") + tr("the files right in it") + ")" : "") + "\n" + numbers(f)).c_str());
  }
}

}  // namespace kk::gui
