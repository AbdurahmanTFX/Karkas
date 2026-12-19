#pragma once
// The schema of a level: blocks, ports, links and their bends, drawn and edited with the mouse (14.5, ADR 0022, 0042-0045).
#include <memory>

#include "kk/gui/worker.hpp"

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
  [[nodiscard]] bool hovered() const;
  void arrange_buttons(const Model& m);  // the toolbar's "Arrange" and its way back
  void square_lines(bool on);
  // Mouse on the schema (ADR 0045): locked — move around, open levels, select, look at contents;
  // free — everything (move, resize, link, bend, edit through menus and tool bars).
  void set_locked(bool on);

 private:
  class Impl;  // src/canvas.cpp
  std::unique_ptr<Impl> impl_;
};

}  // namespace kk::gui
