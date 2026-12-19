#pragma once
// A block on the schema: its title, purpose or note, ports and points, its edge and state (14.5).
#include <cstdint>

#include "frame.hpp"
#include "line_plan.hpp"

namespace kk::gui {

class ManualLayout;
class Marks;
class NoteBook;
class State;

struct BlockCards {
  State& s;
  const NoteBook& book;
  const Marks& marks;
  ManualLayout& layout;
  LinePlan& plan;
  std::uintptr_t hover_pin = 0;  // the point under the mouse in the last frame

  // Every block of the level and those the change adds; fills the pins of `f`.
  void draw(Frame& f);
};

}  // namespace kk::gui
