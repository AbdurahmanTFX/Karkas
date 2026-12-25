#include "kk/gui/tiles.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/viewports.hpp"
#include "kk/gui/widgets.hpp"

namespace kk::gui {

namespace {

struct TileInfo {
  const char* key;     // in gui.json (os_windows, hidden_tabs)
  const char* window;  // window id ("###...")
  ImGuiDir edge;       // default place in the layout
  float w, h;          // default size when floating (in font sizes)
};

constexpr std::array<TileInfo, static_cast<std::size_t>(Tile::Count)> kTiles = {{
    {"side", "###side", ImGuiDir_Left, 20, 40},
    {"inspector", "###Inspector", ImGuiDir_Right, 26, 44},
    {"tickets", "###tile_tickets", ImGuiDir_Down, 60, 22},
    {"agents", "###tile_agents", ImGuiDir_Down, 60, 22},
    {"build", "###tile_build", ImGuiDir_Down, 60, 22},
    {"costs", "###tile_costs", ImGuiDir_Down, 60, 22},
    {"drift", "###tile_drift", ImGuiDir_Down, 60, 22},
    {"run", "###tile_run", ImGuiDir_Down, 60, 22},
    {"terminal", "###tile_terminal", ImGuiDir_Down, 60, 22},
    {"chat", "###chat_window", ImGuiDir_Right, 52, 48},
}};

const TileInfo& info(Tile t) { return kTiles[static_cast<std::size_t>(t)]; }

constexpr ImGuiID kDockSpace = 0x6b61726bu;  // "kark": the same id in every run (kept in the layout file)

// The dockspace node holding `node`, or nullptr when it is not part of our dockspace.
bool in_dockspace(ImGuiDockNode* node) {
  while (node != nullptr && node->ParentNode != nullptr) node = node->ParentNode;
  return node != nullptr && node->ID == kDockSpace;
}

}  // namespace

// --- windows ---------------------------------------------------------------------------------

bool Tiles::tab_visible(const char* key) const {
  return std::find(s_.settings.hidden_tabs.begin(), s_.settings.hidden_tabs.end(), key) == s_.settings.hidden_tabs.end();
}

void Tiles::show_tab(const char* key, bool on) {
  std::erase(s_.settings.hidden_tabs, std::string(key));
  if (!on) s_.settings.hidden_tabs.emplace_back(key);
  s_.settings_changed();
}

bool Tiles::bottom_visible() const {
  if (!s_.settings.show_bottom) return false;
  for (const char* k : {"tickets", "agents", "build", "costs", "drift", "run"}) {
    if (tab_visible(k)) return true;
  }
  return false;  // every tab hidden: no empty panel
}

// --- tiles (ADR 0032) ----------------------------------------------------------------------

TileMode Tiles::mode(Tile t) const {
  const auto& keys = s_.settings.os_windows;
  if (std::find(keys.begin(), keys.end(), info(t).key) != keys.end() && viewports::enabled()) return TileMode::Window;
  ImGuiWindow* w = ImGui::FindWindowByName(info(t).window);
  if (w == nullptr) return TileMode::Docked;  // not drawn yet: the default layout
  return w->DockId != 0 ? TileMode::Docked : TileMode::Floating;
}

void Tiles::dock_new(Tile t) {
  int& asked = tile_request_[static_cast<std::size_t>(t)];
  if (asked == 0 && mode(t) == TileMode::Docked) asked = 1;
}

void Tiles::set_mode(Tile t, TileMode mode) {
  auto i = static_cast<std::size_t>(t);
  std::erase(s_.settings.os_windows, std::string(info(t).key));
  if (mode == TileMode::Window && viewports::enabled()) s_.settings.os_windows.emplace_back(info(t).key);
  std::erase(s_.settings.floating, std::string(info(t).key));
  if (mode == TileMode::Floating) s_.settings.floating.emplace_back(info(t).key);
  tile_request_[i] = mode == TileMode::Docked ? 1 : mode == TileMode::Floating ? 2 : 3;
  s_.settings_changed();
}

void Tiles::build_default_layout() {
  // The layout of ADR 0021 and 0071: the side bar on the left, the inspector on the right, the bottom tabs
  // between them under the schema; the chat, when it is open, has the whole right edge. The central part stays empty.
  ImGui::DockBuilderRemoveNode(kDockSpace);
  ImGui::DockBuilderAddNode(kDockSpace, ImGuiDockNodeFlags_DockSpace);
  ImGui::DockBuilderSetNodeSize(kDockSpace, ImVec2(std::max(200.0f, s_.room.work.w()), std::max(200.0f, s_.room.work.h())));
  ImGuiID center = kDockSpace;
  float side = std::clamp(s_.settings.side_frac, 0.08f, 0.5f);
  float insp = std::clamp(s_.settings.inspector_frac, 0.08f, 0.5f);
  float bottom = std::clamp(s_.settings.bottom_frac, 0.08f, 0.8f);
  ImGuiID chat = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.27f, nullptr, &center);
  ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, side, nullptr, &center);
  ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, insp / std::max(0.2f, 1.0f - side), nullptr, &center);
  ImGuiID down = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, bottom, nullptr, &center);
  for (std::size_t i = 0; i < kTiles.size(); ++i) {
    const auto& ti = kTiles[i];
    if (std::find(s_.settings.os_windows.begin(), s_.settings.os_windows.end(), ti.key) != s_.settings.os_windows.end()) continue;
    ImGuiID node = i == static_cast<std::size_t>(Tile::Chat) ? chat : ti.edge == ImGuiDir_Left ? left : ti.edge == ImGuiDir_Right ? right : down;
    ImGui::DockBuilderDockWindow(ti.window, node);
    last_dock_[i] = node;
  }
  ImGui::DockBuilderFinish(kDockSpace);
  s_.ask.bottom_tab = "tickets";  // the first tab of the bottom tiles in front
}

void Tiles::apply_dock_requests() {
  ImGuiDockNode* central = ImGui::DockBuilderGetCentralNode(kDockSpace);
  for (std::size_t i = 0; i < kTiles.size(); ++i) {
    if (tile_request_[i] != 1) continue;
    tile_request_[i] = 0;
    const auto& ti = kTiles[i];
    // Its last place; else the place of a tile of the same edge; else a new part split off the
    // schema at its default edge.
    ImGuiDockNode* node = ImGui::DockBuilderGetNode(last_dock_[i]);
    if (node == nullptr || !in_dockspace(node) || node->IsCentralNode() || node->IsSplitNode()) {
      node = nullptr;
      for (std::size_t k = 0; k < kTiles.size() && node == nullptr; ++k) {
        if (k == i || kTiles[k].edge != ti.edge || ti.edge != ImGuiDir_Down) continue;  // the bottom panels are tabs of one place
        ImGuiWindow* w = ImGui::FindWindowByName(kTiles[k].window);
        if (w != nullptr && w->DockNode != nullptr && in_dockspace(w->DockNode) && !w->DockNode->IsCentralNode()) node = w->DockNode;
      }
    }
    ImGuiWindow* self = ImGui::FindWindowByName(ti.window);
    if (node == nullptr && ti.edge != ImGuiDir_Down && self != nullptr && central != nullptr) {
      // A side panel takes the whole height: beside the schema with its bottom panels (the chat: at the right edge of
      // everything), never over them.
      const bool chat = i == static_cast<std::size_t>(Tile::Chat);
      ImGuiDockNode* column = central;
      while (column->ParentNode != nullptr && (chat || column->ParentNode->SplitAxis == ImGuiAxis_Y)) column = column->ParentNode;
      const float frac = chat ? 0.27f : i == static_cast<std::size_t>(Tile::Side) ? s_.settings.side_frac : s_.settings.inspector_frac;
      const float part = std::clamp(frac * s_.room.work.w() / std::max(1.0f, column->Size.x), 0.12f, 0.5f);
      ImGui::DockContextQueueDock(ImGui::GetCurrentContext(), nullptr, column, self, ti.edge, ti.edge == ImGuiDir_Right ? 1.0f - part : part, true);
      if (s_.wake) s_.wake();  // docked at the start of the next frame
      continue;
    }
    ImGuiID target = node != nullptr ? node->ID : 0;
    if (target == 0 && central != nullptr) {
      ImGuiID rest = 0;
      target = ImGui::DockBuilderSplitNode(central->ID, ti.edge, ti.edge == ImGuiDir_Down ? 0.3f : 0.25f, nullptr, &rest);
      central = ImGui::DockBuilderGetCentralNode(kDockSpace);
    }
    if (target != 0) {
      ImGui::DockBuilderDockWindow(ti.window, target);
      last_dock_[i] = target;
    }
  }
}

void Tiles::dock_space() {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  s_.room.work = {vp->WorkPos, ImVec2(vp->WorkPos.x + vp->WorkSize.x, vp->WorkPos.y + vp->WorkSize.y)};
  ImGui::SetNextWindowPos(vp->WorkPos, ImGuiCond_Always);
  ImGui::SetNextWindowSize(vp->WorkSize, ImGuiCond_Always);
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGuiWindowFlags fl = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                        ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
                        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                        ImGuiWindowFlags_NoScrollWithMouse;
  ImGui::Begin("###dockhost", nullptr, fl);
  ImGui::PopStyleVar(3);
  if (s_.ask.reset_layout || ImGui::DockBuilderGetNode(kDockSpace) == nullptr) {
    s_.ask.reset_layout = false;
    build_default_layout();
  }
  apply_dock_requests();
  dock_id_ = kDockSpace;
  // The central part is the schema: nothing docks over it, the mouse goes through it.
  ImGui::DockSpace(kDockSpace, ImVec2(0, 0), ImGuiDockNodeFlags_PassthruCentralNode | ImGuiDockNodeFlags_NoDockingOverCentralNode);
  ImGui::End();
  if (ImGuiDockNode* c = ImGui::DockBuilderGetCentralNode(kDockSpace); c != nullptr && c->Size.x > 1 && c->Size.y > 1) {
    s_.room.free = {c->Pos, ImVec2(c->Pos.x + c->Size.x, c->Pos.y + c->Size.y)};
  } else {
    s_.room.free = s_.room.work;
  }
}

bool Tiles::begin(Tile t, const std::string& title, bool* open, ImU32 bg, ImVec2 padding, ImGuiWindowFlags extra) {
  auto i = static_cast<std::size_t>(t);
  const auto& ti = info(t);
  ImGuiWindow* w = ImGui::FindWindowByName(ti.window);
  bool docked = w != nullptr && w->DockIsActive;
  bool out = mode(t) == TileMode::Window;
  // A window of the desktop: never merged back into the main window, decorated by the window
  // manager (its title bar moves and resizes it), with a task bar entry like an application.
  ImGuiWindowClass wc;
  wc.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_NoCloseButton;  // each tab has its own close button
  // Alone in its part of the layout a panel needs no tab: its first row is the title (tile_header, ADR 0071).
  const bool own_title = t == Tile::Side || t == Tile::Inspector || t == Tile::Chat;
  if (own_title && (w == nullptr || w->DockNode == nullptr || w->DockNode->Windows.Size <= 1)) {
    wc.DockNodeFlagsOverrideSet |= static_cast<int>(ImGuiDockNodeFlags_NoTabBar);
  }
  if (out) {
    wc.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge;
    wc.ViewportFlagsOverrideClear = ImGuiViewportFlags_NoDecoration | ImGuiViewportFlags_NoTaskBarIcon;
  }
  ImGui::SetNextWindowClass(&wc);
  float fs = ImGui::GetFontSize();
  ImVec2 size(std::min(ti.w * fs, std::max(200.0f, s_.room.free.w() * 0.9f)), std::min(ti.h * fs, std::max(160.0f, s_.room.free.h() * 0.9f)));
  int& req = tile_request_[i];
  if (out && req == 0 && viewports::virtual_positions() && (w == nullptr || !w->WasActive)) {
    // A window of the desktop shown again (at the start, or after it was hidden) gets a free spot of ImGui's space
    // like a new one, never over the main window there (ADR 0080): else the mouse and the menus of both mix.
    req = 3;
    if (w != nullptr && w->SizeFull.x >= 160 && w->SizeFull.y >= 120) size = w->SizeFull;
  }
  if (req == 2 || req == 3) {
    // Out of the layout (SetNextWindowPos undocks) to the middle of the schema, or to a free
    // spot of the desktop.
    ImVec2 pos = req == 3 ? viewports::spot_for_new_window(size)
                          : ImVec2(s_.room.free.min.x + (s_.room.free.w() - size.x) * 0.5f, s_.room.free.min.y + (s_.room.free.h() - size.y) * 0.4f);
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    req = 0;
    docked = false;
  }
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::col(bg));
  ImGui::PushStyleColor(ImGuiCol_Border, theme::col(theme::kBorder));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, docked || out ? 0.0f : 6.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  ImGuiWindowFlags fl = ImGuiWindowFlags_NoCollapse | extra;
  if (out) fl |= ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoDocking;  // the window manager's title bar
  const bool was_open = open == nullptr || *open;
  bool visible = ImGui::Begin((title + ti.window).c_str(), open, fl);
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
  if (out) {
    // Closed by the window manager (its close button, a key of the compositor): the panel goes back into the main
    // window, nothing is lost (ADR 0080); to hide it, the Windows menu or the menu of its tab there.
    ImGuiViewport* vp = ImGui::GetWindowViewport();
    if (was_open && vp != ImGui::GetMainViewport() && vp->PlatformRequestClose) {
      if (open != nullptr) *open = true;
      set_mode(t, TileMode::Docked);
    }
    if (visible) out_header(t, title);
  }
  if (ImGui::IsWindowDocked()) {
    ImGuiID id = ImGui::GetWindowDockID();
    if (in_dockspace(ImGui::DockBuilderGetNode(id))) last_dock_[i] = id;
    loose_[i] = 0;
  } else if (!out && std::find(s_.settings.floating.begin(), s_.settings.floating.end(), ti.key) == s_.settings.floating.end()) {
    // A panel lies over the others only when the human chose it (the menu of its title). One dropped beside every
    // place, or loose for any other reason, goes back to its own (after a few frames: a drop docks in the next one).
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::GetCurrentContext()->MovingWindow != nullptr) {
      loose_[i] = 0;
    } else if (++loose_[i] > 3) {
      loose_[i] = 0;
      req = 1;
    }
    if (s_.wake) s_.wake();
  }
  // Right click on the tab or the title bar: where the tile goes.
  if (!out && ImGui::BeginPopupContextItem("##tile_menu")) {
    menu_items(t);
    if (t >= Tile::Tickets && t <= Tile::Terminal) {  // a tab of the bottom panel; as an icon it has no cross
      ImGui::Separator();
      if (ImGui::MenuItem(with_icon(Icon::Close, tr("Hide")).c_str())) show_tab(ti.key, false);
    }
    ImGui::EndPopup();
  }
  return visible;
}

void Tiles::menu_items(Tile t) {
  const TileMode now = mode(t);
  if (ImGui::MenuItem(with_icon(Icon::Dock, tr("Dock as a tile")).c_str(), nullptr, now == TileMode::Docked)) set_mode(t, TileMode::Docked);
  if (ImGui::MenuItem(with_icon(Icon::Float, tr("Float inside the window")).c_str(), nullptr, now == TileMode::Floating)) {
    set_mode(t, TileMode::Floating);
  }
  if (ImGui::MenuItem(with_icon(Icon::PopOut, tr("Separate window")).c_str(), nullptr, now == TileMode::Window, viewports::enabled())) {
    set_mode(t, TileMode::Window);
  }
}

void Tiles::out_header(Tile t, const std::string& title) {
  const float em = ImGui::GetFontSize();
  const float fh = ImGui::GetFrameHeight();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
  // The button says what it does; in a narrow window its icon alone, the words in its tooltip.
  const char* back = tr("Back into the main window");
  const bool words = right - p.x >= ui::icon_button_width(Icon::Dock, back) + em * 6;
  const float bw = words ? ui::icon_button_width(Icon::Dock, back) : ui::icon_button_width(Icon::Dock, nullptr);
  const float room = std::max(1.0f, right - bw - em * 0.5f - p.x);
  ImGui::InvisibleButton("##out_title", ImVec2(room, fh));
  if (ImGui::BeginPopupContextItem("##out_menu")) {
    menu_items(t);
    if (t >= Tile::Tickets && t <= Tile::Terminal) {
      ImGui::Separator();
      if (ImGui::MenuItem(with_icon(Icon::Close, tr("Hide")).c_str())) show_tab(info(t).key, false);
    }
    ImGui::EndPopup();
  }
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", tr("Right click: where this panel stands"));
  // The icon of the name in the font that has it, the words in the font of titles.
  std::string name = title;
  float x = p.x;
  const auto lead = static_cast<unsigned char>(name.empty() ? 0 : name[0]);
  if (const auto space = name.find(' '); (lead == 0xEE || lead == 0xEF) && space != std::string::npos && space <= 4) {
    const std::string glyph = name.substr(0, space);
    ImGui::GetWindowDrawList()->AddText(ImVec2(x, p.y + (fh - em) * 0.5f), ImGui::GetColorU32(theme::col(theme::kTextMuted)), glyph.c_str());
    x += ImGui::CalcTextSize(glyph.c_str()).x + em * 0.45f;
    name = name.substr(space + 1);
  }
  ImGui::GetWindowDrawList()->AddText(theme::title_font(), em, ImVec2(x, p.y + (fh - em) * 0.5f), ImGui::GetColorU32(theme::col(theme::kText)),
                                      ui::ellipsize(name, std::max(1.0f, room - (x - p.x))).c_str());
  ImGui::SetCursorScreenPos(ImVec2(right - bw, p.y));
  if (ui::icon_button("##dock_back", Icon::Dock, tr("Put this panel back into the main window of Karkas"), false, words ? back : nullptr)) {
    set_mode(t, TileMode::Docked);
  }
  // A line under the row, across the window.
  const ImVec2 wp = ImGui::GetWindowPos();
  const float y = std::max(ImGui::GetItemRectMax().y, p.y + fh) + 4;
  ImGui::GetWindowDrawList()->AddLine(ImVec2(wp.x, y), ImVec2(wp.x + ImGui::GetWindowWidth(), y), ImGui::GetColorU32(theme::col(theme::kBorder)));
  ImGui::SetCursorScreenPos(ImVec2(p.x, y + 6));
}

bool Tiles::alone() const {
  const ImGuiWindow* w = ImGui::GetCurrentWindow()->RootWindow;
  return w->DockIsActive && w->DockNode != nullptr && w->DockNode->IsNoTabBar();
}

bool Tiles::header(Tile t, const char* title, const std::function<void()>& own) {
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  const float em = ImGui::GetFontSize();
  const float fh = ImGui::GetFrameHeight();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float cross = ImGui::CalcTextSize(icon(Icon::Close)).x + ImGui::GetStyle().FramePadding.x * 2;
  const float right = w->Pos.x + w->Size.x - std::min(w->WindowPadding.x, em * 0.5f);
  const float more = own ? cross : 0;
  const float room = std::max(1.0f, right - cross - more - p.x);
  // The name is the handle: a drag takes the panel elsewhere, a right click lists the places.
  ImGui::InvisibleButton("##title", ImVec2(room, fh));
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) ImGui::StartMouseMovingWindowOrNode(w, w->DockNode, true);
  if (ImGui::BeginPopupContextItem("##title_menu")) {
    menu_items(t);
    ImGui::EndPopup();
  }
  if (title[0] != '\0') {
    ImGui::GetWindowDrawList()->AddText(theme::title_font(), em, ImVec2(p.x, p.y + (fh - em) * 0.5f), ImGui::GetColorU32(theme::col(theme::kText)),
                                        ui::ellipsize(title, room).c_str());
  }
  if (own) {
    ImGui::SetCursorScreenPos(ImVec2(right - cross - more, p.y));
    own();
  }
  ImGui::SetCursorScreenPos(ImVec2(right - cross, p.y));
  return ui::icon_button("##close_tile", Icon::Close, tr("Hide"));
}

}  // namespace kk::gui
