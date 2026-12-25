#pragma once
// Tiles over the schema (ADR 0021, 0032): the schema keeps the whole work area behind a dockspace whose central part is empty
// and lets the mouse through; the side bar, the inspector, the bottom tabs and the chat are tiles: docked (dragged by their
// tab to any edge, tabbed together), floating inside the main window, or windows of the desktop. Showing, hiding or resizing
// a tile never changes the size of the schema.
#include <imgui.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

#include "kk/gui/i18n.hpp"

namespace kk::gui {

class State;

enum class Tile { Side, Inspector, Tickets, Agents, Build, Costs, Drift, Run, Terminal, Chat, Count };
enum class TileMode { Docked, Floating, Window };

class Tiles {
 public:
  explicit Tiles(State& s) : s_(s) {}

  void dock_space();  // the dockspace host over the work area; State::room.free = its central part
  // Begins the window of a tile (End() always follows); false when it is collapsed or hidden.
  bool begin(Tile t, const std::string& title, bool* open, ImU32 bg, ImVec2 padding, ImGuiWindowFlags extra = 0);
  void menu_items(Tile t);  // dock / float / own window (context menu of the tab and the header button)
  // Alone in its part of the layout a panel has no tab: its first row is the title, the handle to drag it by and
  // the cross (true when pressed). Beside others or floating the tab or the title bar does that.
  [[nodiscard]] bool alone() const;
  bool header(Tile t, const char* title, const std::function<void()>& own = {});  // `own`: an icon button of the panel, before the cross
  [[nodiscard]] bool tab_visible(const char* key) const;
  void show_tab(const char* key, bool on);
  void dock_new(Tile t);  // a tile the saved layout does not know yet takes its default edge

 private:
  // Where a tile is now (a hidden tile: where it was last).
  [[nodiscard]] TileMode mode(Tile t) const;
  // Moves a tile: into the layout (its last place, or its default edge), floating inside the
  // main window, or out into a window of the desktop. Applied when the tile is drawn next.
  void set_mode(Tile t, TileMode mode);
  void build_default_layout();
  void apply_dock_requests();
  // The first row of a tile that is a window of the desktop (ADR 0080): its name, a right click lists the places, and
  // the button that brings it back into the main window. A tiling compositor draws no title bar of its own.
  void out_header(Tile t, const std::string& title);
  [[nodiscard]] bool bottom_visible() const;

  State& s_;
  std::uint32_t dock_id_ = 0;
  std::array<std::uint32_t, static_cast<std::size_t>(Tile::Count)> last_dock_{};  // node a tile was docked in
  std::array<int, static_cast<std::size_t>(Tile::Count)> loose_{};                // frames it lies over the others unasked
  std::array<int, static_cast<std::size_t>(Tile::Count)> tile_request_{};         // 0 none, 1 dock, 2 float, 3 window
};

}  // namespace kk::gui
