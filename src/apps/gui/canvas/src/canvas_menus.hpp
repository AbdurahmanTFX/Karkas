#pragma once
// The menus of the schema: of a line, a block or note, and the empty place. Locked (ADR 0045), they only look.
#include <imgui.h>

#include <string>
#include <vector>

#include "bends.hpp"
#include "frame.hpp"
#include "lines.hpp"
#include "schema_edits.hpp"

namespace kk::gui {

class Canvas;
class Design;
class NoteBook;
class SketchLayer;
class State;

class CanvasMenus {
 public:
  CanvasMenus(Canvas& canvas, State& s, NoteBook& book, Design& design, SketchLayer& layer, Bends& bends, SchemaEdits& edits)
      : canvas_(canvas), s_(s), book_(book), design_(design), layer_(layer), bends_(bends), edits_(edits) {}

  // Inside the editor, while it is suspended.
  void open(const Frame& f, const Lines& lines);  // the one a right click asks for
  void draw(Frame& f, Lines& lines);

 private:
  void open_line_menu(const Planned& line);
  void draw_line_menu(const Frame& f);
  void draw_remove_links();
  void draw_block_menu(Frame& f);
  void note_items(Frame& f, const analysis::BlockRow* b);
  void locked_items(Frame& f, const analysis::BlockRow* b);
  void block_items(Frame& f, const analysis::BlockRow* b);
  void draw_empty_menu(Frame& f, Lines& lines);
  void add_items(const Frame& f);
  void new_note(const char* dialog, const std::string& topic);
  void square_lines_item();
  void pin_item(const analysis::BlockRow* b);
  void ai_item(const analysis::BlockRow* b);
  void own_item(const analysis::BlockRow* b);
  void zip_item(const analysis::BlockRow* b);
  void open_folder_item(const analysis::BlockRow* b);

  Canvas& canvas_;
  State& s_;
  NoteBook& book_;
  Design& design_;
  SketchLayer& layer_;
  Bends& bends_;
  SchemaEdits& edits_;
  std::vector<LinkDesc> links_;  // of the line whose menu is open
  std::string line_key_;         // its key (for "Straighten the line")
  ImVec2 empty_at_{0, 0};        // where the menu of the empty place was opened (canvas coordinates)
  int ignore_empty_ = 0;         // frames in which the editor's right click on its background is not one
};

}  // namespace kk::gui
