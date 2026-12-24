#pragma once
// The sketch on the schema (ADR 0035): its blocks and dependencies as ghosts, the bar over them, the menu and the dialog of a
// sketch block, and what is given to the architect.
#include <imgui.h>

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kk/gui/worker.hpp"

namespace kk::gui {

class Design;
class State;

class SketchLayer {
 public:
  SketchLayer(State& s, Design& design) : s_(s), design_(design) {}

  struct Drawn {                                     // in this frame, by the ids of the node editor
    std::map<std::uintptr_t, std::string> nodes;     // node id -> sketch block id
    std::map<std::uintptr_t, std::string> pin_of;    // pin id -> sketch block id
    std::map<std::uintptr_t, std::string> pin_port;  // pin id -> "fn update" of a function or port row
  } drawn;
  void menu_of(const std::string& id) { target_ = id; }                                // the block the menu is opened for
  std::map<std::string, ImVec2> take_realized() { return std::exchange(apply_, {}); }  // the places place_realized found
  void hide();                                                                         // nothing of it is drawn in this frame
  void edit(const std::string& id);                                                    // its dialog
  void new_block(ImVec2 at);                                                           // the dialog of a new one
  void remove(std::string id);                                                         // it goes with its dependencies
  void draw_bar(const Model& m);
  void draw(const Model& m, int underlay_channel);  // inside the node editor, under the links
  void new_link(std::uintptr_t a, std::uintptr_t b, const std::map<std::uintptr_t, std::string>& pin_of);
  void popups(const Model& m);  // the menu of a sketch block and the block dialog

 private:
  // The functions and ports of the block in the dialog: a direction (0 fn, 1 in, 2 out), the rest of the line, and the
  // port the row showed when the dialog opened ("fn update"; dependencies that reach it follow a rename).
  struct FormRow {
    int dir = 0;
    std::string text;
    std::string was;
  };
  void send(const Model& m);
  void place_realized(const Model& m);  // realized blocks take the places the human drew them at

  State& s_;
  Design& design_;
  double polled_ = 0;                                       // when the file was looked at: the engine writes it too, after a design
  std::map<std::string, std::pair<ImVec2, ImVec2>> socks_;  // sketch block id → in / out socket (canvas)
  std::map<std::string, ImVec2> apply_;                     // realized blocks to be moved to the places drawn for them
  std::string target_;                                      // sketch block of the open menu / dialog ("" = a new one)
  bool dialog_ = false;
  ImVec2 new_pos_{0, 0};
  std::string sk_name_, sk_purpose_;
  int sk_kind_ = 0;
  std::vector<FormRow> sk_ports_;
  int sk_port_focus_ = -1;                    // the row that takes the keyboard (a new one)
  bool sk_add_port_ = false;                  // the dialog opens with a new function row
  std::map<std::string, ImVec2> port_socks_;  // "<block id>|fn update" → its socket (canvas)
};

}  // namespace kk::gui
