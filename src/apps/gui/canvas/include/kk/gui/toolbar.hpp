#pragma once
// The row over the schema: the address at the left, the tools at the right (ADR 0043).
#include <string>

#include "kk/gui/address_bar.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

class AiLink;
class Canvas;
class Design;
class SketchLayer;
class State;

class Toolbar {
 public:
  Toolbar(State& s, AiLink& ai, Design& design, SketchLayer& layer, Canvas& canvas)
      : s_(s), ai_(ai), design_(design), layer_(layer), canvas_(canvas), address_(s) {}

  void view_items();  // what the schema shows and how: the menu "View" and the toolbar
  void draw(const Model& m);

 private:
  void model_chip(const Model& m);
  void block_chip(const Model& m);  // where the AIs of the user do the work (docs/adr/0131)
  void block_ai(const std::string& block);
  void notes_tools(const Model& m);
  void tools(const Model& m);
  void view_button();  // the menu of what the schema shows
  void lock_button();

  State& s_;
  AiLink& ai_;
  Design& design_;
  SketchLayer& layer_;
  Canvas& canvas_;
  AddressBar address_;
  float width_ = 0;  // of the tools in the last frame: they stand at the right (ADR 0043)
};

}  // namespace kk::gui
