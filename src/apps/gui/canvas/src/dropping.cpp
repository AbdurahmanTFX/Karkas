#include "dropping.hpp"

#include <fmt/format.h>
#include <imgui_internal.h>
#include <imgui_node_editor.h>

#include <algorithm>
#include <cfloat>
#include <utility>
#include <vector>

#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "manual_layout.hpp"

namespace ed = ax::NodeEditor;

namespace kk::gui {

namespace {

const ImVec2 kNewBlock(220, 110);  // about as large as a block of the library comes out
constexpr float kAsk = 60;          // kept free below it for the question whether it may stay

bool dragged() {
  const auto* p = ImGui::GetDragDropPayload();
  return p != nullptr && p->IsDataType(kLibraryDrag);
}

Box on_screen(const Box& b) { return {ed::CanvasToScreen(b.a), ed::CanvasToScreen(b.b)}; }

}  // namespace

bool Dropping::waits(const Model& m) const {
  const auto& d = s_.lit.dropped;
  return !d.change.empty() && s_.lit.ghost && m.req.change == d.change && m.ghost.id == d.change;
}

Box Dropping::seen() const {
  const auto& free = s_.room.free;
  return {ed::ScreenToCanvas(ImVec2(free.min.x, free.min.y + s_.room.chrome_h)), ed::ScreenToCanvas(free.max)};
}

void Dropping::settle(const Frame& f) {
  auto& d = s_.lit.dropped;
  if (!d.change.empty()) {
    const auto c = std::ranges::find(f.m.changes, d.change, &project::Change::id);
    if (c != f.m.changes.end() && c->status.value != "pending") {  // decided, here or elsewhere
      if (c->status.value != "approved") new_.clear();
      if (s_.req.change == d.change) s_.req.change.clear();
      d = {};
    }
  }
  if (new_.empty() || f.nested || view_ != view_name(f.m)) return;
  const auto& nodes = f.m.graph.nodes;
  if (std::ranges::none_of(nodes, [&](const auto& n) { return new_.contains(n.id); })) return;
  for (const auto* places : {&others_, &new_}) {
    for (const auto& [id, at] : *places) {
      if (std::ranges::contains(nodes, id, &layout::Node::id)) layout_.move(id, at);
    }
  }
  new_.clear();
  settled_ = true;
}

void Dropping::save(const Frame& f) {
  if (std::exchange(settled_, false)) layout_.save(f.m);
}

void Dropping::place(Frame& f, const std::string& unit, Box* box) {
  const auto& d = s_.lit.dropped;
  if (!waits(f.m) || !d.here) return;
  if (std::exchange(placed_, d.change) != d.change) new_.clear();
  view_ = view_name(f.m);
  const ImVec2 size(box->b.x - box->a.x, box->b.y - box->a.y);
  if (const auto there = new_.find(unit); there != new_.end()) {
    *box = {there->second, ImVec2(there->second.x + size.x, there->second.y + size.y)};
    return;
  }
  std::vector<DropBox> taken;
  for (const auto& [id, b] : f.places) taken.push_back({.id = id, .group = false, .box = b});
  const Box view = seen();
  const ImVec2 at = free_place(taken, ImVec2(d.x + size.x * 0.5f, d.y + (size.y + kAsk) * 0.5f), ImVec2(size.x, size.y + kAsk), view);
  *box = {at, ImVec2(at.x + size.x, at.y + size.y)};
  new_[unit] = at;
  if (at.x < view.a.x || at.y < view.a.y || at.x + size.x > view.b.x || at.y + size.y > view.b.y) s_.ask.fit_frames = 3;  // it is to be seen
}

void Dropping::aim(const Frame& f) {
  asks_ = waits(f.m);
  if (asks_) {
    others_.clear();
    for (const auto& n : f.m.graph.nodes) {
      if (const auto at = f.places.find(n.id); at != f.places.end()) others_[n.id] = at->second.a;
    }
    Box all{ImVec2(FLT_MAX, FLT_MAX), ImVec2(-FLT_MAX, -FLT_MAX)};
    for (const auto* g : f.ghost.blocks) {
      const auto& b = f.places.at("ghost:" + g->id);
      all = {ImVec2(std::min(all.a.x, b.a.x), std::min(all.a.y, b.a.y)), ImVec2(std::max(all.b.x, b.b.x), std::max(all.b.y, b.b.y))};
    }
    asks_ = all.a.x < all.b.x;
    if (asks_) asked_at_ = ed::CanvasToScreen(ImVec2(all.a.x, all.b.y));
  }
  if (!dragged()) return;
  std::vector<DropBox> blocks;
  for (const auto& n : f.m.graph.nodes) {
    const auto* b = f.snap.block(n.id);
    if (const auto at = f.places.find(n.id); b != nullptr && at != f.places.end()) blocks.push_back({.id = n.id, .group = b->kind == "group", .box = at->second});
  }
  spot_ = drop_spot(blocks, f.scope, f.frame_under, ImGui::GetMousePos(), ImVec2(kNewBlock.x, kNewBlock.y + kAsk), seen());
  lit_ = landing_ = {};
  if (!spot_.unit.empty()) lit_ = on_screen(f.places.at(spot_.unit));
  else if (!f.frame_under.empty()) lit_ = on_screen(f.frame_box);
  if (spot_.here) landing_ = on_screen({spot_.at, ImVec2(spot_.at.x + kNewBlock.x, spot_.at.y + kNewBlock.y)});
}

void Dropping::take(ImVec2 min, ImVec2 max) { land(spot_, min, max, lit_); }

void Dropping::take_empty(ImVec2 min, ImVec2 max) {
  landing_ = {};
  land({.into = s_.req.scope, .user = {}, .unit = {}, .here = true, .at = ImVec2(0, 0)}, min, max, {ImVec2(min.x + 6, min.y + 6), ImVec2(max.x - 6, max.y - 6)});
}

void Dropping::land(const DropSpot& spot, ImVec2 min, ImVec2 max, Box lit) {
  if (!dragged() || !ImGui::BeginDragDropTargetCustom(ImRect(min, max), ImGui::GetID("##library_drop"))) return;
  const auto* carried = ImGui::AcceptDragDropPayload(kLibraryDrag, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect | ImGuiDragDropFlags_AcceptNoPreviewTooltip);
  if (carried == nullptr) return ImGui::EndDragDropTarget();
  const std::string node = static_cast<const char*>(carried->Data);
  std::string where;
  if (s_.settings.schema_locked) {
    where = with_icon(Icon::Lock, tr("The schema is locked"));
    ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
  } else {
    auto* dl = ImGui::GetWindowDrawList();
    const ImU32 color = ImGui::GetColorU32(theme::col(theme::kGreen));
    dl->PushClipRect(min, max, true);
    if (lit.a.x < lit.b.x) dl->AddRect(ImVec2(lit.a.x - 3, lit.a.y - 3), ImVec2(lit.b.x + 3, lit.b.y + 3), color, 9.0f, 0, 2.0f);
    if (landing_.a.x < landing_.b.x) {
      dl->AddRectFilled(landing_.a, landing_.b, ImGui::GetColorU32(theme::col(theme::kGreen, 0.10f)), 8.0f);
      dl->AddRect(landing_.a, landing_.b, color, 8.0f, 0, 1.5f);
    }
    dl->PopClipRect();
    where = !spot.user.empty() ? fmt::format(fmt::runtime(tr("{} calls it")), spot.user) : !spot.into.empty() ? fmt::format(fmt::runtime(tr("In the group {}")), spot.into) : std::string(tr("At the top level"));
    if (carried->IsDelivery()) s_.ask.library_drop = {.node = node, .into = spot.into, .user = spot.user, .here = spot.here, .x = spot.at.x, .y = spot.at.y};
  }
  if (ImGui::BeginTooltip()) {
    ImGui::TextUnformatted(node.c_str());
    ui::muted("%s", where.c_str());
    ImGui::EndTooltip();
  }
  ImGui::EndDragDropTarget();
}

void Dropping::ask(ImVec2 min, ImVec2 max) {
  if (!asks_) return;
  const auto& d = s_.lit.dropped;
  const float fs = ImGui::GetFontSize(), gap = std::round(fs * 0.5f);
  const std::string yes = with_icon(Icon::Check, tr("Approve")), no = with_icon(Icon::Close, tr("Reject"));
  const ImVec2 size(ui::button_width(yes.c_str()) + ui::button_width(no.c_str()) + gap * 3, ImGui::GetFrameHeight() + gap * 2);
  const ImVec2 at(std::clamp(asked_at_.x, min.x + gap, std::max(min.x + gap, max.x - size.x - gap)), std::clamp(asked_at_.y + gap, min.y + gap, std::max(min.y + gap, max.y - size.y - gap)));
  ImGui::SetCursorScreenPos(at);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kCardBg));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(gap, gap));
  ImGui::BeginChild("##dropped", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
  if (ui::primary_button(yes)) s_.worker.approve_change(d.change);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", fmt::format(fmt::runtime(tr("{} waits for your approval")), d.change).c_str());
  ImGui::SameLine(0, gap);
  if (ImGui::Button(no.c_str())) s_.worker.reject_change(d.change);
  ImGui::EndChild();
}

}  // namespace kk::gui
