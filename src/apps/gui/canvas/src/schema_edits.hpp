#pragma once
// The schema changed by the mouse and the Delete key (14.6): a line drawn between two points, lines and blocks removed. A change
// of cards goes through the checked preview; in design mode only the sketch changes; locked, nothing does.
#include <string>
#include <vector>

#include "frame.hpp"
#include "lines.hpp"

namespace kk::gui {

class Design;
class SketchLayer;
class State;

class SchemaEdits {
 public:
  SchemaEdits(State& s, Design& design, SketchLayer& layer) : s_(s), design_(design), layer_(layer) {}

  // Inside the editor, after everything is drawn.
  void draw_link(const Frame& f);
  void take_deleted(const Frame& f, const Lines& lines);

  void unlink(std::vector<LinkDesc> links);
  void remove_block(const std::string& id);

 private:
  void link_notes(const Frame& f, const std::string& from, const std::string& to);
  void link_blocks(const std::string& from, const std::string& to);

  State& s_;
  Design& design_;
  SketchLayer& layer_;
};

}  // namespace kk::gui
