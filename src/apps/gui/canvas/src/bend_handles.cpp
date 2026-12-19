#include "bend_handles.hpp"

#include <algorithm>
#include <vector>

#include "kk/gui/block_look.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"

namespace kk::gui {

namespace {

void button(const std::string& label, ImVec2 c, float r) {
  ImGui::SetCursorScreenPos(ImVec2(c.x - r * 1.6f, c.y - r * 1.6f));
  ImGui::InvisibleButton(label.c_str(), ImVec2(r * 3.2f, r * 3.2f));
}

void draw_bend(ImVec2 c, float radius, float px, ImU32 color, bool hot) {
  auto* dl = ImGui::GetWindowDrawList();
  const float r = hot ? radius * 1.25f : radius;
  dl->AddCircleFilled(c, r + 1.5f * px, theme::with_alpha(theme::kEditorBg, 0.9f));
  dl->AddCircleFilled(c, r, color);
  dl->AddCircle(c, r, theme::with_alpha(theme::kLift, 0.9f), 0, 1.5f * px);
}

void draw_plus(ImVec2 c, float radius, float px, ImU32 color, bool hot) {
  auto* dl = ImGui::GetWindowDrawList();
  const float r = hot ? radius * 1.15f : radius * 0.8f;
  dl->AddCircleFilled(c, r, theme::with_alpha(theme::kEditorBg, hot ? 0.94f : 0.75f));
  dl->AddCircle(c, r, color, 0, 1.5f * px);
  dl->AddLine(ImVec2(c.x - r * 0.55f, c.y), ImVec2(c.x + r * 0.55f, c.y), color, 1.4f * px);
  dl->AddLine(ImVec2(c.x, c.y - r * 0.55f), ImVec2(c.x, c.y + r * 0.55f), color, 1.4f * px);
}

}  // namespace

void BendHandles::drop() {
  key_.clear();
  index_ = -1;
}

void BendHandles::take(const std::string& key, std::size_t index, const std::string& label) {
  key_ = key;
  index_ = static_cast<int>(index);
  label_ = label;
}

void BendHandles::draw(const std::string& key, ImVec2 a, ImVec2 b, const Mids& mids, ImVec4 color, float zoom) {
  const Look look{a, b, radius(zoom), 1.0f / zoom, ImGui::GetColorU32(with_alpha(color, 1.0f))};
  if (!key_.empty()) {
    drag(look);
  } else if (draw_bends(key, look)) {
    draw_mids(key, mids, look);
  }
}

void BendHandles::drag(const Look& look) {
  auto it = bends_.points.find(key_);
  if (it == bends_.points.end() || index_ < 0 || index_ >= static_cast<int>(it->second.size())) {
    drop();
    return;
  }
  ImVec2& bend = it->second[static_cast<std::size_t>(index_)];
  button(label_, bend_point(look.a, look.b, bend), look.r);
  if (!ImGui::IsItemActive()) {
    drop();
    bends_.save();
    return;
  }
  bend = bend_rel(look.a, look.b, ImGui::GetMousePos());
  bends_.changed();
  ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
  draw_bend(bend_point(look.a, look.b, bend), look.r, look.px, look.color, true);
}

bool BendHandles::draw_bends(const std::string& key, const Look& look) {
  auto it = bends_.points.find(key);
  if (it == bends_.points.end()) return true;
  auto& pts = it->second;
  int remove = -1;
  for (std::size_t k = 0; k < pts.size(); ++k) {
    const ImVec2 c = bend_point(look.a, look.b, pts[k]);
    const std::string label = "##bend" + key + "#" + std::to_string(k);
    button(label, c, look.r);
    const bool hot = ImGui::IsItemHovered();
    if (hot) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
      tip_ = tr("Double click: remove the bend");
    }
    if (ImGui::IsItemActivated()) {
      if (bends_.ortho.erase(key) > 0) bends_.changed();  // moved by hand: a free line from now on
      if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        remove = static_cast<int>(k);
      } else {
        take(key, k, label);
      }
    }
    draw_bend(c, look.r, look.px, look.color, hot);
  }
  if (remove < 0) return true;
  pts.erase(pts.begin() + remove);
  if (pts.empty()) bends_.points.erase(it);
  bends_.changed();
  bends_.save();
  return false;
}

void BendHandles::draw_mids(const std::string& key, const Mids& mids, const Look& look) {
  for (const auto& [c, place] : mids) {
    const std::string label = "##mid" + key + "#" + std::to_string(place);
    button(label, c, look.r);
    const bool hot = ImGui::IsItemHovered();
    if (hot) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
      tip_ = tr("Drag to bend the line here");
    }
    if (ImGui::IsItemActivated() && key_.empty()) {
      auto& pts = bends_.points[key];
      const std::size_t at = std::min(place, pts.size());
      pts.insert(pts.begin() + static_cast<std::ptrdiff_t>(at), bend_rel(look.a, look.b, c));
      bends_.changed();
      take(key, at, label);
    }
    draw_plus(c, look.r, look.px, look.color, hot);
  }
}

}  // namespace kk::gui
