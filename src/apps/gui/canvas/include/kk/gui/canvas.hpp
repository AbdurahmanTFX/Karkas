#pragma once
// The schema of a level: blocks, ports, links and their bends, drawn and edited with the mouse (14.5, ADR 0022, 0042-0045).
#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "kk/analysis/snapshot.hpp"
#include "kk/gui/worker.hpp"
#include "kk/layout/layout.hpp"

namespace ax::NodeEditor {
struct EditorContext;
}  // namespace ax::NodeEditor

namespace kk::gui {

class Design;
class Marks;
class NoteBook;
class SketchLayer;
class State;

class Canvas {
 public:
  Canvas(State& s, NoteBook& book, Marks& marks, Design& design, SketchLayer& layer);
  ~Canvas();
  Canvas(const Canvas&) = delete;
  Canvas& operator=(const Canvas&) = delete;

  void begin_frame(const Model& m);  // each frame, before anything is drawn
  void draw(const Model& m);
  void draw_empty(const Model& m);  // an empty level: its first block; an empty project: the chat
  void set_all_levels(const Model& m, bool on);
  [[nodiscard]] bool hovered() const { return hovered_; }
  void arrange_buttons(const Model& m);  // the toolbar's "Arrange" and its way back
  void square_lines(bool on);
  // Mouse on the schema (ADR 0045): locked — move around, open levels, select, look at contents;
  // free — everything (move, resize, link, bend, edit through menus and tool bars).
  void set_locked(bool on);

 private:
  // One link of the schema, by value (the snapshot may change while a menu is open).
  struct LinkDesc {
    std::string kind, src_block, src_port, dst_block, dst_port;
  };
  struct ArrangeUndo {
    std::string view;
    std::map<std::string, layout::Pos> manual;         // the level's positions before
    std::map<std::string, std::vector<ImVec2>> bends;  // its lines' bends before (empty: straight)
    std::set<std::string> ortho;                       // which of them were drawn with right angles
  };
  void fit_view();  // fit the blocks into the part of the schema that no panel covers
  // Default size of a block at scale 1 (the text fits at font scale 1) and its size now.
  std::pair<float, float> base_size(const Model& m, const std::string& id) const;
  std::pair<float, float> node_size(const Model& m, const std::string& id) const;
  // Ports of a block from a per-model map (the snapshot keeps them in one flat list).
  const std::vector<const analysis::PortRow*>& ports_of(const Model& m, const std::string& id) const;
  void save_view(const Model& m, bool reset_sizes = false, const std::string& reset_one = "");
  void unlink(std::vector<LinkDesc> links);  // KSL preview, then removal
  void use_colors();
  void load_bends();
  void save_bends();

  State& s_;
  NoteBook& book_;
  Marks& marks_;
  Design& design_;
  SketchLayer& layer_;
  ImVec2 canvas_min_{0, 0}, canvas_max_{0, 0};
  ImVec2 bg_menu_at_{0, 0};  // where the canvas menu was opened (canvas coordinates)
  mutable std::uint64_t ports_serial_ = ~0ULL;
  mutable std::unordered_map<std::string, std::vector<const analysis::PortRow*>> ports_cache_;
  mutable std::uint64_t node_serial_ = ~0ULL;
  mutable std::unordered_map<std::string, std::size_t> node_index_;
  ax::NodeEditor::EditorContext* ed_ = nullptr;
  std::string navigated_view_;
  std::map<std::string, std::pair<float, float>> placed_;  // node positions we set
  unsigned schema_colors_ = 0;                             // theme::version() the schema was coloured with
  std::vector<LinkDesc> menu_links_;                       // links of the line whose menu is open
  std::string menu_line_key_;                              // its key (for "Straighten the line")
  int suppress_bg_menu_ = 0;                               // frames in which the editor's background menu is ignored
  // Lines bent by the user (ADR 0022): the points a line passes through, as (u, v) in the frame of
  // its ends, by the line's key; kept in .karkas/bends.json.
  std::map<std::string, std::vector<ImVec2>> bends_;
  std::uint64_t bends_version_ = 0;                           // bumped on every change: the plan of lines is made again
  std::set<std::string> ortho_;                               // lines routed by "Arrange": drawn with right angles (ADR 0042)
  std::map<std::string, std::vector<ImVec2>> nested_routes_;  // the nested view's lines around its blocks (ADR 0044)
  std::size_t nested_routes_sig_ = 0;                         // of the picture they were made for
  std::string bend_drag_key_;                                 // the line whose bend is dragged
  int bend_drag_index_ = -1;                                  // that bend
  std::string bend_drag_label_;                               // the handle pressed (the same id keeps it pressed)
  std::string canvas_selected_;                               // the selection the canvas shows (its own, or set from State::req.selected)
  std::string hover_unit_;                                    // block under the mouse on the schema (last frame)
  std::string hover_frame_;                                   // opened group whose path bar is under the mouse
  bool hovered_ = false;                                      // the mouse is over the schema (it sets its own cursor)
  bool drag_from_node_ = false;                               // the left drag started on a block (move cursor)
  bool locked_press_ = false;                                 // locked: the left press was on a block or a point (a hint while dragging)
  // block resizing
  std::string resizing_;
  std::pair<float, float> resize_start_{0, 0};
  std::pair<float, float> resize_mouse_{0, 0};
  std::pair<float, float> live_size_{0, 0};
  std::map<std::string, std::pair<float, float>> sizes_;  // saved, not in the model yet; {0,0} = auto
  std::uint64_t sizes_serial_ = 0;
  std::uintptr_t hover_pin_ = 0;  // connection point under the mouse (last frame)
  bool relayout_ = false;         // "auto layout": re-apply positions from the next model
  std::uint64_t relayout_serial_ = 0;
  std::optional<ArrangeUndo> arrange_undo_;
};

}  // namespace kk::gui
