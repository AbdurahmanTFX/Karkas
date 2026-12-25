#pragma once
// One frame of the schema: what it shows, filled step by step by the parts that draw it, and what the mouse asked for in it.
#include <string>

#include "highlight.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/gui/worker.hpp"
#include "line_plan.hpp"
#include "pins.hpp"
#include "places.hpp"
#include "units.hpp"

namespace kk::gui {

inline constexpr float kPadX = 6.0f;  // inside a block, around its text
inline constexpr float kPadY = 4.0f;

// The name of the level's layout file.
inline std::string view_name(const Model& m) { return m.req.scope.empty() ? "root" : m.req.scope; }

struct Frame {
  Frame(const Model& model, Units& u) : m(model), snap(*model.snap), scope(model.req.scope), units(u) {}

  const Model& m;
  const analysis::Snapshot& snap;
  const std::string& scope;  // the level this model describes
  Units& units;
  bool locked = false;   // the mouse changes nothing (ADR 0045)
  bool nested = false;   // groups opened in place: a temporary view, not saved
  bool hovered = false;  // the mouse is over the schema
  int underlay = 0;      // the draw channel under lines and blocks

  Highlight lit;
  Places places;
  GhostView ghost;
  Pins pins;

  std::string header_hit;    // group to close if the mouse is pressed now
  std::string header_frame;  // opened group whose path bar is under the mouse
  Box frame_box;             // of frame_under
  std::string frame_under;   // the innermost opened group around the mouse (a click on the empty place selects it)

  std::string go_into;       // the level to open when the frame is drawn
  bool reset_one = false;    // the block of the menu goes back to the size of its text
  bool auto_layout = false;  // all of them, and their places
};

}  // namespace kk::gui
