#include "manual_layout.hpp"

#include <imgui_node_editor.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "frame.hpp"
#include "kk/gui/metrics.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "node_text.hpp"

namespace ed = ax::NodeEditor;

namespace kk::gui {

namespace {

constexpr float kGrip = 11.0f;  // on screen, at any zoom

}  // namespace

void ManualLayout::begin_frame(const Model& m) {
  if (m.serial > sizes_serial_ && resizing_.empty()) sizes_.clear();  // the model has them now
  if (std::exchange(s_.ask.reset_sizes, false)) save(m, true);
}

ManualLayout::Size ManualLayout::base_size(const Model& m, const std::string& id) const {
  const auto* b = m.snap->block(id);
  if (b == nullptr) return {kMinBlockW, kMinBlockH};
  // Port rows (pin_rows of metrics.hpp, from the per-model map instead of a scan of every port).
  int left = 0;
  int right = 0;
  if (b->kind != "group") {
    for (const auto* p : ports_of(m, id)) (p->dir == "out" ? right : left)++;
  }
  auto [w, h] = base_block_size(b->id, b->kind, b->purpose, left, right, s_.req.char_w, s_.req.line_h);
  return {static_cast<float>(w), static_cast<float>(h)};
}

ManualLayout::Size ManualLayout::size(const Model& m, const std::string& id) const {
  if (resizing_ == id) return live_size_;
  if (auto it = sizes_.find(id); it != sizes_.end()) {
    if (it->second.first > 0) return it->second;
    auto [w, h] = base_size(m, id);
    return {std::max(w * s_.settings.block_scale, kMinBlockW), std::max(h * s_.settings.block_scale, kMinBlockH)};
  }
  if (nodes_serial_ != m.serial || nodes_.size() != m.graph.nodes.size()) {
    nodes_.clear();
    for (std::size_t i = 0; i < m.graph.nodes.size(); ++i) nodes_[m.graph.nodes[i].id] = i;
    nodes_serial_ = m.serial;
  }
  if (auto it = nodes_.find(id); it != nodes_.end()) {
    const auto& n = m.graph.nodes[it->second];
    return {static_cast<float>(n.w), static_cast<float>(n.h)};
  }
  return base_size(m, id);
}

const std::vector<const analysis::PortRow*>& ManualLayout::ports_of(const Model& m, const std::string& id) const {
  if (ports_serial_ != m.serial) {
    ports_.clear();
    for (const auto& p : m.snap->ports) ports_[p.block].push_back(&p);
    ports_serial_ = m.serial;
  }
  static const std::vector<const analysis::PortRow*> none;
  auto it = ports_.find(id);
  return it == ports_.end() ? none : it->second;
}

void ManualLayout::place_blocks(const Model& m) {
  bool apply = s_.shown.layout != m.layout_key;
  if (relayout_ && m.serial > relayout_serial_) {
    apply = true;  // the model after "auto layout" has no manual positions
    relayout_ = false;
  }
  if (!apply) return;
  for (const auto& n : m.graph.nodes) {
    auto it = m.level.pos.find(n.id);
    if (it == m.level.pos.end()) continue;
    move(n.id, ImVec2(static_cast<float>(it->second.x), static_cast<float>(it->second.y)));
  }
  if (std::exchange(s_.ask.fit_next, false)) s_.ask.fit_frames = 3;
}

void ManualLayout::move(const std::string& id, ImVec2 to) {
  ed::SetNodePosition(hid("node:" + id), to);
  placed_[id] = {to.x, to.y};
}

void ManualLayout::draw_grip(const std::string& unit, ImVec2 o, float inner_w, float inner_h, Size now) {
  const float grip = std::min({kGrip / std::max(ed::GetCurrentZoom(), 0.05f), inner_w / 4, inner_h / 3});
  ImGui::SetCursorScreenPos(ImVec2(o.x + inner_w - grip, o.y + inner_h - grip));
  ImGui::InvisibleButton(("##grip" + unit).c_str(), ImVec2(grip, grip));
  const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
  const ImVec2 mouse = ImGui::GetMousePos();
  if (ImGui::IsItemActivated()) {
    resizing_ = unit;
    resize_start_ = live_size_ = now;
    resize_mouse_ = {mouse.x, mouse.y};
  }
  if (ImGui::IsItemActive() && resizing_ == unit) {
    live_size_ = {std::clamp(resize_start_.first + mouse.x - resize_mouse_.first, kMinBlockW, kMaxBlockW),
                  std::clamp(resize_start_.second + mouse.y - resize_mouse_.second, kMinBlockH, kMaxBlockH)};
  }
  if (ImGui::IsItemDeactivated() && resizing_ == unit) {
    sizes_[unit] = live_size_;
    resizing_.clear();
    resized_ = true;
  }
  if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);
  const ImVec2 c(o.x + inner_w, o.y + inner_h);
  const ImU32 col = ImGui::GetColorU32(theme::col(theme::kLift, hot ? 0.9f : 0.35f));
  for (int k = 1; k <= 3; ++k) {
    const float d = grip * 0.27f * static_cast<float>(k);
    ImGui::GetWindowDrawList()->AddLine(ImVec2(c.x - d, c.y), ImVec2(c.x, c.y - d), col, 1.2f * grip / kGrip);
  }
}

bool ManualLayout::moved(const std::map<std::uintptr_t, std::string>& drawn) const {
  ed::SetCurrentEditor(editor_);
  const bool any = std::any_of(drawn.begin(), drawn.end(), [&](const auto& node) {
    const ImVec2 p = ed::GetNodePosition(node.first);
    auto it = placed_.find(node.second);
    return it == placed_.end() || std::fabs(it->second.first - p.x) > 1 || std::fabs(it->second.second - p.y) > 1;
  });
  ed::SetCurrentEditor(nullptr);
  return any;
}

void ManualLayout::save_changes(const Model& m, const std::map<std::uintptr_t, std::string>& drawn, bool nested) {
  const bool resized = std::exchange(resized_, false);
  if (resized || (ImGui::IsMouseReleased(0) && resizing_.empty() && !nested && moved(drawn))) save(m);
}

void ManualLayout::save(const Model& m, bool reset_sizes, const std::string& reset_one) {
  std::map<std::string, layout::Pos> out;
  ed::SetCurrentEditor(editor_);
  for (const auto& n : m.graph.nodes) {
    auto p = ed::GetNodePosition(hid("node:" + n.id));
    layout::Pos pos{p.x, p.y};
    bool manual = false;
    if (auto it = sizes_.find(n.id); it != sizes_.end()) {
      manual = it->second.first > 0;
      if (manual) {
        pos.w = it->second.first;
        pos.h = it->second.second;
      }
    } else if (auto mt = m.manual.find(n.id); mt != m.manual.end() && mt->second.w > 0) {
      manual = true;
      pos.w = mt->second.w;
      pos.h = mt->second.h;
    }
    if (reset_sizes || n.id == reset_one || !manual) {
      pos.w = 0;
      pos.h = 0;
      if (reset_sizes || n.id == reset_one) sizes_[n.id] = {0, 0};
    }
    out[n.id] = pos;
    placed_[n.id] = {p.x, p.y};
  }
  ed::SetCurrentEditor(nullptr);
  sizes_serial_ = m.serial;
  s_.worker.save_positions(view_name(m), out);
}

void ManualLayout::replace(const Model& m, const std::map<std::string, layout::Pos>& places) {
  s_.worker.save_positions(view_name(m), places);
  relayout_ = true;
  relayout_serial_ = m.serial;
}

void ManualLayout::reset(const Model& m) {
  for (const auto& n : m.graph.nodes) sizes_[n.id] = {0, 0};
  sizes_serial_ = m.serial;
  replace(m, {});
  s_.ask.fit_frames = 4;
}

}  // namespace kk::gui
