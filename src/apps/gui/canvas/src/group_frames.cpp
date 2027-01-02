#include "group_frames.hpp"

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_node_editor.h>

#include <algorithm>
#include <cfloat>
#include <map>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/layout/layout.hpp"
#include "node_text.hpp"

namespace ed = ax::NodeEditor;

namespace kk::gui {

namespace {

constexpr float kPad = static_cast<float>(layout::kFramePad) - 2.0f;
constexpr float kHead = static_cast<float>(layout::kFrameTitle) - kPad;

using Rects = std::map<std::string, ImRect>;

// Around the current rectangles of their blocks, so they follow when blocks are moved. `groups`: the deepest first.
Rects frame_rects(const Frame& f, const std::vector<const layout::Box*>& groups) {
  Rects rects;
  for (const auto* g : groups) {
    const std::string inside = g->id + ".";
    ImRect r(ImVec2(FLT_MAX, FLT_MAX), ImVec2(-FLT_MAX, -FLT_MAX));
    bool any = false;
    for (const auto& n : f.m.graph.nodes) {
      if (!n.id.starts_with(inside)) continue;
      auto nid = hid("node:" + n.id);
      ImVec2 pos = ed::GetNodePosition(nid);
      ImVec2 size = ed::GetNodeSize(nid);
      if (size.x <= 0) size = ImVec2(static_cast<float>(n.w), static_cast<float>(n.h));
      r.Add(pos);
      r.Add(ImVec2(pos.x + size.x, pos.y + size.y));
      any = true;
    }
    for (const auto* added : f.ghost.blocks) {  // by the change shown over the schema
      if (!added->id.starts_with(inside)) continue;
      const auto& b = f.places.at("ghost:" + added->id);
      r.Add(ImRect(b.a, b.b));
      any = true;
    }
    for (const auto& [id, inner] : rects) {
      if (id.starts_with(inside)) r.Add(inner);
    }
    if (!any) continue;
    r.Min.x -= kPad;
    r.Max.x += kPad;
    r.Max.y += kPad;
    r.Min.y -= kPad + kHead;
    rects[g->id] = r;
  }
  return rects;
}

class GroupFrame {
 public:
  GroupFrame(Frame& f, const State& s, const std::string& id, const ImRect& r, bool headers_hot)
      : f_(f), id_(id), r_(r), picked_(s.is_picked(id)), headers_hot_(headers_hot), mouse_(ImGui::GetMousePos()), dl_(ImGui::GetWindowDrawList()) {
    lit_ = !f.lit.dimming || std::any_of(f.lit.lit.begin(), f.lit.lit.end(), [&](const std::string& u) { return u.starts_with(id + "."); });
  }

  void draw() {
    draw_tray();
    if (hot(r_.Min, ImVec2(r_.Max.x, r_.Min.y + kHead))) f_.header_frame = id_;
    draw_path();
    draw_up();
  }

 private:
  [[nodiscard]] bool hot(ImVec2 a, ImVec2 b) const {
    return headers_hot_ && mouse_.x >= a.x && mouse_.x < b.x && mouse_.y >= a.y && mouse_.y < b.y;
  }

  // A quiet tray: the state of the group only touches its title row.
  void draw_tray() {
    const auto* b = f_.snap.block(id_);
    const ImU32 state = ImGui::ColorConvertFloat4ToU32(with_alpha(status_color(b != nullptr ? b->status : "design"), 1.0f));
    const ImVec4 edge = picked_ ? theme::col(theme::kAccentSoft) : theme::col(theme::kBorderStrong, lit_ ? 1.0f : 0.35f);
    const ImVec4 head = theme::col(theme::mix(theme::kCardHead, state, 0.10f), lit_ ? 1.0f : 0.35f);
    dl_->AddRectFilled(r_.Min, r_.Max, ImGui::GetColorU32(theme::col(theme::kSideBg, lit_ ? 0.65f : 0.25f)), 8.0f);
    dl_->AddRect(r_.Min, r_.Max, ImGui::GetColorU32(edge), 8.0f, 0, picked_ ? 2.5f : 1.0f);
    dl_->AddRectFilled(r_.Min, ImVec2(r_.Max.x, r_.Min.y + kHead), ImGui::GetColorU32(head), 8.0f, ImDrawFlags_RoundCornersTop);
  }

  // Path from the current level: "group / subgroup"; each part closes its group.
  void draw_path() {
    const std::string rel = f_.scope.empty() ? id_ : id_.substr(f_.scope.size() + 1);
    const auto parts = base::split(rel, '.');
    std::string group = f_.scope;
    float x = r_.Min.x + 8;
    for (std::size_t i = 0; i < parts.size(); ++i) {
      group = group.empty() ? parts[i] : group + "." + parts[i];
      const float w = ImGui::CalcTextSize(parts[i].c_str()).x;
      button(ImVec2(x - 3, r_.Min.y + 2), ImVec2(x + w + 3, r_.Min.y + kHead - 2), group);
      dl_->AddText(ImVec2(x, text_y()), text_color(), parts[i].c_str());
      x += w;
      if (i + 1 < parts.size()) {
        dl_->AddText(ImVec2(x, text_y()), ImGui::GetColorU32(ImGuiCol_TextDisabled), " / ");
        x += ImGui::CalcTextSize(" / ").x;
      }
    }
  }

  // "▲" on the right: close this group, back to the level above.
  void draw_up() {
    const char* up = "▲";
    ImVec2 a(r_.Max.x - ImGui::CalcTextSize(up).x - 12, r_.Min.y + 2);
    button(a, ImVec2(r_.Max.x - 4, r_.Min.y + kHead - 2), id_);
    dl_->AddText(ImVec2(a.x + 4, text_y()), text_color(), up);
  }

  void button(ImVec2 a, ImVec2 b, const std::string& closes) {
    if (!hot(a, b)) return;
    dl_->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_HeaderHovered), 4.0f);
    f_.header_hit = closes;
  }

  [[nodiscard]] float text_y() const { return r_.Min.y + (kHead - ImGui::GetFontSize()) * 0.5f; }
  [[nodiscard]] ImU32 text_color() const { return ImGui::GetColorU32(ImGuiCol_Text, lit_ ? 1.0f : 0.35f); }

  Frame& f_;
  const std::string& id_;
  ImRect r_;
  bool picked_;
  bool headers_hot_;
  bool lit_ = false;
  ImVec2 mouse_;  // canvas space inside the editor
  ImDrawList* dl_;
};

}  // namespace

void draw_group_frames(Frame& f, const State& s, const std::string& hover_unit) {
  if (!f.nested) return;
  std::vector<const layout::Box*> groups;
  for (const auto& b : f.m.nested) {
    if (b.group) groups.push_back(&b);
  }
  std::stable_sort(groups.begin(), groups.end(), [](const layout::Box* a, const layout::Box* b) { return a->depth > b->depth; });
  const Rects rects = frame_rects(f, groups);

  const ImVec2 mouse = ImGui::GetMousePos();
  auto under = std::find_if(groups.begin(), groups.end(), [&](const layout::Box* g) {
    auto it = rects.find(g->id);
    if (it == rects.end() || f.snap.block(g->id) == nullptr) return false;  // a group a change adds is none yet: nothing to choose or to close
    const ImRect& r = it->second;
    return mouse.x >= r.Min.x && mouse.x < r.Max.x && mouse.y >= r.Min.y && mouse.y < r.Max.y;
  });
  if (under != groups.end()) {
    f.frame_under = (*under)->id;
    f.frame_box = {rects.at(f.frame_under).Min, rects.at(f.frame_under).Max};
  }

  for (auto g = groups.rbegin(); g != groups.rend(); ++g) {  // outer frames first
    auto it = rects.find((*g)->id);
    if (it != rects.end()) GroupFrame(f, s, it->first, it->second, hover_unit.empty() && f.snap.block(it->first) != nullptr).draw();
  }
  if (!f.header_hit.empty()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
}

}  // namespace kk::gui
