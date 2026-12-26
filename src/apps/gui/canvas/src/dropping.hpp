#pragma once
// A block of the library dragged onto the schema (docs/adr/0108): what is under the mouse says where it will come, the change it becomes is
// approved beside it, and the block stays where it was let go.
#include <imgui.h>

#include <map>
#include <string>

#include "drop_spot.hpp"
#include "frame.hpp"

namespace kk::gui {

class ManualLayout;
class State;

class Dropping {
 public:
  Dropping(State& s, ManualLayout& layout) : s_(s), layout_(layout) {}

  // --- inside the editor ---
  void settle(const Frame& f);                   // a block that was approved takes the place it was let go at
  void place(Frame& f, const std::string& unit, Box* box);  // a new block of the change, while it waits there
  void aim(const Frame& f);                      // what is under the mouse

  // --- after it ---
  void take(ImVec2 min, ImVec2 max);             // the schema lies there on the screen
  void take_empty(ImVec2 min, ImVec2 max);       // a level without blocks
  void ask(ImVec2 min, ImVec2 max);              // approve or reject it
  void save(const Frame& f);

 private:
  [[nodiscard]] Box seen() const;                  // of the schema, inside the editor
  [[nodiscard]] bool waits(const Model& m) const;  // the change of the block that was dropped, on the schema
  void land(const DropSpot& spot, ImVec2 min, ImVec2 max, Box lit);

  State& s_;
  ManualLayout& layout_;
  DropSpot spot_;       // under the mouse, in this frame
  Box lit_, landing_;   // on the screen: what is under the mouse, and where the block will stand
  // The level as it was while the change waited: it is laid out anew once the block is there, but nothing else is to move.
  std::string view_, placed_;  // its name, and the change whose blocks have their places
  std::map<std::string, ImVec2> new_, others_;
  bool settled_ = false;  // in this frame
  ImVec2 asked_at_{0, 0};  // on the screen, under the first new block
  bool asks_ = false;
};

}  // namespace kk::gui
