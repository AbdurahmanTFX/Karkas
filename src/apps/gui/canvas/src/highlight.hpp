#pragma once
// What is lit on the schema: the hovered block (schema or tree) and the Shift+clicked ones keep their links and partners lit,
// the blocks selected with Ctrl+Shift the lines between them (docs/adr/0072); everything else is dimmed.
#include <set>
#include <string>
#include <utility>

#include "kk/gui/worker.hpp"
#include "units.hpp"

namespace kk::gui {

class State;

struct Highlight {
  std::set<std::string> focus;
  std::set<std::string> picked;                               // the units the selected blocks show on
  std::set<std::pair<std::string, std::string>> picked_pairs;  // units with a link between two selected blocks
  std::set<std::string> lit;                                  // all of them and their partners
  bool dimming = false;
  bool soft = false;  // only a selection: it stays while the human works, so the rest steps back but can still be read

  [[nodiscard]] bool pair(const std::string& a, const std::string& b) const {
    return focus.contains(a) || focus.contains(b) || picked_pairs.contains({a, b}) || picked_pairs.contains({b, a});
  }
};

// `hover_unit`, `hover_frame`: the block and the opened group under the mouse in the last frame.
Highlight find_highlight(const State& s, const Model& m, Units& units, const std::string& hover_unit, const std::string& hover_frame);

}  // namespace kk::gui
