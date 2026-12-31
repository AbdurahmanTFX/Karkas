#pragma once
// The lines of the schema in this frame (ADR 0021, 0022, 0042-0044). The node editor draws the plain ones; those with bends or
// right angles are drawn here, and so are the handles, the arrows and the links a change adds or removes.
#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "bend_handles.hpp"
#include "bends.hpp"
#include "frame.hpp"
#include "line_plan.hpp"
#include "line_shapes.hpp"
#include "nested_routes.hpp"

namespace kk::gui {

class State;

// One link of the schema, by value (the snapshot may change while a menu is open).
struct LinkDesc {
  std::string kind, src_block, src_port, dst_block, dst_port;
};

class Lines {
 public:
  Lines(State& s, Bends& bends) : s_(s), bends_(bends), handles_(bends) {}

  void collect(Frame& f, const LinePlan& plan);  // from which point to which each line goes; the plain ones to the editor
  void draw(Frame& f);                           // their shapes, the one under the mouse, the handles, the arrows
  void drop_bend() { handles_.drop(); }

  // --- after draw(), until the next collect() ---
  [[nodiscard]] const Planned* under_mouse() const { return hover_ < 0 ? nullptr : drawn_[static_cast<std::size_t>(hover_)].line; }
  // It is drawn here: the editor does not know it, its tooltip and menu come from here.
  [[nodiscard]] bool own_under_mouse() const { return hover_ >= 0 && drawn_[static_cast<std::size_t>(hover_)].own; }
  [[nodiscard]] const std::string& tip() const { return handles_.tip(); }
  [[nodiscard]] const Planned* find(std::uintptr_t lid) const;  // a line by its id
  [[nodiscard]] bool any_bent() const;
  void straighten_all();

  [[nodiscard]] static std::vector<LinkDesc> links_of(const Planned& p);
  [[nodiscard]] static bool removable(const Planned& p) { return p.kind != "handed"; }  // it stands on a card as a link
  [[nodiscard]] static std::string bundle_text(const Planned& p);  // what a line of several links shows; "" for one

 private:
  struct Drawn {
    const Planned* line;
    Socket from, to;
    ImVec4 color;
    float thick;
    bool lit;
    bool bent;  // it has the user's points
    bool own;   // drawn here, not by the editor: bent, or every line when lines have right angles
  };
  struct GhostLine {
    Socket from, to;
    ImVec4 color;
  };

  // Color: of the block the line starts at (data source, called/used block) or of the kind; dimmed when another block is in
  // focus, brighter and thicker when it belongs to the focus.
  [[nodiscard]] std::pair<ImVec4, float> style(const Frame& f, const Planned& p) const;
  void shape(const Frame& f);  // the geometry of every line
  void shape(const Frame& f, const Drawn& d, std::vector<Seg>& out, Mids& mids) const;
  [[nodiscard]] std::vector<ImVec2> points(const Frame& f, const Drawn& d) const;  // its sockets and the bends between them
  void find_hovered(const Frame& f);
  [[nodiscard]] int bend_near(const Frame& f, ImVec2 mouse, float reach) const;
  [[nodiscard]] int line_near(ImVec2 mouse, float reach) const;
  void draw_own(const Frame& f) const;
  void draw_handles(const Frame& f);
  void draw_arrows(const Frame& f) const;

  State& s_;
  Bends& bends_;
  BendHandles handles_;
  NestedRoutes routes_;
  float strength_ = 0;  // of the editor's curves
  float zoom_ = 1;
  std::vector<Drawn> drawn_;
  std::vector<GhostLine> ghosts_;
  std::unordered_map<std::uintptr_t, const Planned*> by_id_;
  std::vector<std::vector<Seg>> shapes_;  // of drawn_
  std::vector<Mids> mids_;                // the "+" handles of each
  int hover_ = -1;                        // the line under the mouse (~7 px on screen), or the one whose bend is dragged
};

}  // namespace kk::gui
