#include "kk/gui/corners.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <utility>
#include <vector>

#include "kk/gui/anim.hpp"
#include "kk/gui/theme_colors.hpp"

namespace kk::gui::corners {

namespace {

// What is pulled: a corner of a free window, or the borders of two dock nodes.
struct Grip {
  ImGuiID window = 0;
  bool right = false, bottom = false;  // which corner
  ImGuiID split_x = 0, split_y = 0;    // the nodes whose children lie side by side, and one over the other
  [[nodiscard]] bool any() const { return window != 0 || split_x != 0; }
};

Grip g_held;
ImVec2 g_offset;  // from the mouse to the corner, as it was taken

ImGuiID own_id() { return ImHashStr("##kk_corner"); }

ImVec2 corner_of(const ImGuiWindow& w, const Grip& c) {
  return {w.Pos.x + (c.right ? w.Size.x : 0.0f), w.Pos.y + (c.bottom ? w.Size.y : 0.0f)};
}

// --- free windows ---------------------------------------------------------------------------------------------

Grip window_corner(const ImGuiWindow& w, ImVec2 m) {
  constexpr int kFixed = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Tooltip;
  if ((w.Flags & kFixed) != 0 || w.DockIsActive || w.Collapsed || !w.WasActive || w.AutoFitFramesX > 0 || w.AutoFitFramesY > 0) return {};
  const float em = ImGui::GetFontSize();
  const float outer = std::max(4.0f, GImGui->WindowsBorderHoverPadding);
  const float reach = std::min(em * 1.3f, std::min(w.Size.x, w.Size.y) * 0.3f);  // along the sides
  const float thin = em * 0.35f;                                                // off them: the buttons of a title stay free
  for (const auto& [right, bottom] : std::array<std::pair<bool, bool>, 4>{{{false, false}, {true, false}, {false, true}, {true, true}}}) {
    const Grip c{.window = w.ID, .right = right, .bottom = bottom};
    const ImVec2 at = corner_of(w, c);
    const float dx = right ? at.x - m.x : m.x - at.x;
    const float dy = bottom ? at.y - m.y : m.y - at.y;
    if (dx < -outer || dy < -outer || dx > reach || dy > reach) continue;
    if (std::min(dx, dy) <= thin || (bottom && std::max(dx, dy) <= em * 0.9f)) return c;
  }
  return {};
}

void pull_window(ImGuiWindow& w, const Grip& c, ImVec2 to, bool inside) {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  if (inside && w.Viewport == vp) {
    to.x = std::clamp(to.x, vp->WorkPos.x, vp->WorkPos.x + vp->WorkSize.x);
    to.y = std::clamp(to.y, vp->WorkPos.y, vp->WorkPos.y + vp->WorkSize.y);
  }
  const ImGuiStyle& st = ImGui::GetStyle();
  const ImGuiWindow* front = w.DockNodeAsHost != nullptr && w.DockNodeAsHost->VisibleWindow != nullptr ? w.DockNodeAsHost->VisibleWindow : &w;
  const float min_h = std::max(st.WindowMinSize.y, front->TitleBarHeight + front->MenuBarHeight + std::max(0.0f, st.WindowRounding - 1.0f));
  // The opposite corner stays where it is.
  const ImVec2 far_end(w.Pos.x + w.Size.x, w.Pos.y + w.Size.y);
  const ImVec2 size(std::round(std::max(st.WindowMinSize.x, c.right ? to.x - w.Pos.x : far_end.x - to.x)),
                    std::round(std::max(min_h, c.bottom ? to.y - w.Pos.y : far_end.y - to.y)));
  const ImVec2 pos(c.right ? w.Pos.x : far_end.x - size.x, c.bottom ? w.Pos.y : far_end.y - size.y);
  if (pos.x != w.Pos.x || pos.y != w.Pos.y) ImGui::SetWindowPos(&w, pos, ImGuiCond_Always);
  if (size.x != w.Size.x || size.y != w.Size.y) ImGui::SetWindowSize(&w, size, ImGuiCond_Always);
}

void show_corner(const ImGuiWindow& w, const Grip& c, float alpha) {
  const float r = std::min(w.WindowRounding, std::min(w.Size.x, w.Size.y) * 0.5f);
  const float len = r + ImGui::GetFontSize() * 0.9f;
  const ImVec2 at = corner_of(w, c);
  const float sx = c.right ? -1.0f : 1.0f, sy = c.bottom ? -1.0f : 1.0f;
  auto* dl = ImGui::GetForegroundDrawList(w.Viewport);
  dl->PathLineTo(ImVec2(at.x, at.y + sy * len));
  dl->PathLineTo(ImVec2(at.x, at.y + sy * r));
  dl->PathBezierQuadraticCurveTo(at, ImVec2(at.x + sx * r, at.y), 12);
  dl->PathLineTo(ImVec2(at.x + sx * len, at.y));
  dl->PathStroke(ImGui::GetColorU32(theme::kAccentSoft, alpha), 0, 2.5f);
}

// --- docked panels --------------------------------------------------------------------------------------------

struct Border {
  ImGuiDockNode* node = nullptr;
  ImVec2 a, b;  // from end to end
};

bool border_of(ImGuiDockNode* n, Border* out) {
  if (n == nullptr || !n->IsSplitNode() || n->HostWindow == nullptr) return false;
  const ImGuiDockNode* c0 = n->ChildNodes[0];
  const ImGuiDockNode* c1 = n->ChildNodes[1];
  if (c0 == nullptr || c1 == nullptr || !c0->IsVisible || !c1->IsVisible) return false;
  const bool x = n->SplitAxis == ImGuiAxis_X;
  ImGuiDockNodeFlags fixed = ImGuiDockNodeFlags_NoResize;
  fixed |= x ? ImGuiDockNodeFlags_NoResizeX : ImGuiDockNodeFlags_NoResizeY;
  if (((c0->MergedFlags | c1->MergedFlags) & fixed) != 0) return false;
  if (x) {
    const float at = (c0->Pos.x + c0->Size.x + c1->Pos.x) * 0.5f;
    *out = {n, ImVec2(at, c0->Pos.y), ImVec2(at, c0->Pos.y + c0->Size.y)};
  } else {
    const float at = (c0->Pos.y + c0->Size.y + c1->Pos.y) * 0.5f;
    *out = {n, ImVec2(c0->Pos.x, at), ImVec2(c0->Pos.x + c0->Size.x, at)};
  }
  return true;
}

// How far a point is from a border: straight to it, or to its nearer end.
float distance(const Border& b, ImVec2 m) {
  const float dx = m.x - std::clamp(m.x, b.a.x, b.b.x);
  const float dy = m.y - std::clamp(m.y, b.a.y, b.b.y);
  return std::max(std::abs(dx), std::abs(dy));
}

// The border across and the border down that are both under the mouse: they meet there.
Grip junction(const ImGuiWindow& hovered, ImVec2 m) {
  const float near_by = std::max(6.0f, ImGui::GetFontSize() * 0.5f);
  Grip found;
  float best_x = near_by, best_y = near_by;
  for (const auto& e : GImGui->DockContext.Nodes.Data) {
    auto* n = static_cast<ImGuiDockNode*>(e.val_p);
    Border b;
    if (!border_of(n, &b) || n->HostWindow->RootWindowDockTree != hovered.RootWindowDockTree) continue;
    const float d = distance(b, m);
    const bool x = n->SplitAxis == ImGuiAxis_X;
    if (d > (x ? best_x : best_y)) continue;
    (x ? best_x : best_y) = d;
    (x ? found.split_x : found.split_y) = n->ID;
  }
  return found.split_x != 0 && found.split_y != 0 ? found : Grip{};
}

// The leaves that lie along a border, on one side of it (as ImGui finds them for its own splitter).
void along(ImGuiDockNode* n, ImGuiAxis axis, int side, std::vector<ImGuiDockNode*>* out) {
  if (n->IsLeafNode()) {
    out->push_back(n);
    return;
  }
  const bool both = n->ChildNodes[0]->IsVisible && n->ChildNodes[1]->IsVisible;
  for (int i : {0, 1}) {
    if (n->ChildNodes[i]->IsVisible && (n->SplitAxis != axis || side == i || !both)) along(n->ChildNodes[i], axis, side, out);
  }
}

// Moves the border of `n` to `to`, as its own splitter would: the panels that do not touch it keep their size. ImGui
// places the children by these sizes when the dock space is drawn, later in this frame.
void move_border(ImGuiDockNode* n, float to) {
  Border b;
  if (!border_of(n, &b)) return;
  const auto axis = static_cast<ImGuiAxis>(n->SplitAxis);
  ImGuiDockNode* c0 = n->ChildNodes[0];
  ImGuiDockNode* c1 = n->ChildNodes[1];
  const float least = ImGui::GetStyle().WindowMinSize[axis];
  std::array<std::vector<ImGuiDockNode*>, 2> beside;
  along(c0, axis, 1, &beside[0]);
  along(c1, axis, 0, &beside[1]);
  float lo = c0->Pos[axis] + least;
  float hi = c1->Pos[axis] + c1->Size[axis] - least;
  for (const auto* l : beside[0]) lo = std::max(lo, l->Pos[axis] + least);
  for (const auto* l : beside[1]) hi = std::min(hi, l->Pos[axis] + l->Size[axis] - least);
  if (hi <= lo) return;
  const float by = std::round(std::clamp(to, lo, hi) - (c0->Pos[axis] + c0->Size[axis]));
  if (by == 0.0f) return;
  c0->Size[axis] += by;
  c0->SizeRef[axis] = c0->Size[axis];
  c1->Pos[axis] += by;
  c1->Size[axis] -= by;
  c1->SizeRef[axis] = c1->Size[axis];
  for (int side : {0, 1}) {
    for (ImGuiDockNode* l : beside[static_cast<std::size_t>(side)]) {
      for (; l->ParentNode != n; l = l->ParentNode) {
        if (l->ParentNode->SplitAxis == axis) l->ParentNode->ChildNodes[side]->WantLockSizeOnce = true;
      }
    }
  }
  ImGui::MarkIniSettingsDirty();
}

void show_border(const Border& b, float alpha) {
  ImGui::GetForegroundDrawList(b.node->HostWindow->Viewport)->AddLine(b.a, b.b, ImGui::GetColorU32(theme::kAccentSoft, alpha), 2.0f);
}

}  // namespace

void begin_frame(bool inside) {
  ImGuiContext& g = *GImGui;
  const ImVec2 m = g.IO.MousePos;
  const ImGuiID id = own_id();
  const bool held = g.ActiveId == id;
  if (held && (!g.IO.MouseDown[0] || !ImGui::IsMousePosValid(&m))) {
    ImGui::ClearActiveID();
    g_held = {};
    return;
  }
  Grip c = held ? g_held : Grip{};
  if (!held) {
    // Only a free mouse: nothing else is pulled, and no button went down somewhere before.
    if (g.ActiveId != 0 || g.MovingWindow != nullptr || g.DragDropActive || g.HoveredWindow == nullptr || !ImGui::IsMousePosValid(&m)) return;
    if (g.IO.MouseDown[1] || g.IO.MouseDown[2] || (g.IO.MouseDown[0] && !g.IO.MouseClicked[0])) return;
    c = window_corner(*g.HoveredWindow->RootWindowDockTree, m);
    if (!c.any()) c = junction(*g.HoveredWindow, m);
    if (!c.any()) return;
  }
  ImGuiWindow* w = c.window != 0 ? ImGui::FindWindowByID(c.window) : nullptr;
  Border bx, by;
  if (c.window != 0 ? w == nullptr
                    : !border_of(ImGui::DockContextFindNodeByID(&g, c.split_x), &bx) || !border_of(ImGui::DockContextFindNodeByID(&g, c.split_y), &by)) {
    if (held) ImGui::ClearActiveID();  // it was closed meanwhile
    return;
  }
  ImGui::SetHoveredID(id);
  if (!held && g.IO.MouseClicked[0]) {
    const ImVec2 at = w != nullptr ? corner_of(*w, c) : ImVec2(bx.a.x, by.a.y);
    g_held = c;
    g_offset = ImVec2(at.x - m.x, at.y - m.y);
    if (w != nullptr) ImGui::FocusWindow(w);
    ImGui::SetActiveID(id, w != nullptr ? w : bx.node->HostWindow);
  }
  if (g.ActiveId == id) ImGui::KeepAliveID(id);
  const ImVec2 to(m.x + g_offset.x, m.y + g_offset.y);
  // The key of the fade: this corner, or this pair of borders.
  const std::array<ImGuiID, 4> place = {c.window, c.split_x, c.split_y, static_cast<ImGuiID>((c.right ? 1 : 0) + (c.bottom ? 2 : 0))};
  const float alpha = 0.9f * anim::to(ImHashData(place.data(), sizeof(place), id), 1.0f, 0.12f, 0.0f);
  if (w != nullptr) {
    if (held) pull_window(*w, c, to, inside);
    ImGui::SetMouseCursor(c.right == c.bottom ? ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeNESW);
    show_corner(*w, c, alpha);
    return;
  }
  if (held) {
    move_border(bx.node, to.x);
    move_border(by.node, to.y);
    (void)border_of(bx.node, &bx);
    (void)border_of(by.node, &by);
  }
  ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
  show_border(bx, alpha);
  show_border(by, alpha);
}

}  // namespace kk::gui::corners
