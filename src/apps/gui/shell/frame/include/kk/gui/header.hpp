#pragma once
// The top of the window (ADR 0071): the menus, the search of everything, the run buttons, and what a key does.
#include <memory>
#include <string>
#include <vector>

#include "kk/gui/export_dialog.hpp"
#include "kk/gui/keys.hpp"
#include "kk/gui/palette.hpp"
#include "kk/gui/picker.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

class AiLink;
class Canvas;
class Design;
class EditorPanel;
class NoteBook;
class RunPanel;
class State;
class TerminalPanel;
class Tiles;
class Toolbar;

class Header {
 public:
  Header(State& s, AiLink& ai, NoteBook& book, Design& design, Tiles& tiles, Canvas& canvas, Toolbar& toolbar, RunPanel& run, TerminalPanel& terminal,
         EditorPanel& editor)
      : s_(s),
        ai_(ai),
        book_(book),
        design_(design),
        tiles_(tiles),
        canvas_(canvas),
        toolbar_(toolbar),
        run_(run),
        terminal_(terminal),
        editor_(editor),
        leaving_(s) {}

  void draw(const Model* m);
  [[nodiscard]] bool palette_open() const { return palette_open_; }
  [[nodiscard]] bool busy() const { return leaving_.busy(); }  // an archive is being written

 private:
  void file_menu();
  void project_menu(const Model* m);  // the menu "Project" (ADR 0082)
  void view_menu(const Model* m);
  void show_guide();  // the reference, in the settings window
  void window_keys(const Model* m);
  void act(const Model* m, keys::Action a);  // what a key or a command of the search does
  // The search of everything: blocks, functions, notes, commands and projects in one field.
  void open_palette();
  void collect_palette(const Model* m);
  void run_palette_item(const Model* m, const PaletteItem& it);
  void draw_palette(const Model* m);
  void windows_menu();
  void mode_items();
  void switch_mode(bool notes);
  void show_picker(bool create = false);
  void show_picker_for(bool create, bool notes);  // the picker of one workspace (ADR 0038)

  State& s_;
  AiLink& ai_;
  NoteBook& book_;
  Design& design_;
  Tiles& tiles_;
  Canvas& canvas_;
  Toolbar& toolbar_;
  RunPanel& run_;
  TerminalPanel& terminal_;
  EditorPanel& editor_;
  ExportDialog leaving_;  // a zip, a block for the library
  bool palette_open_ = false;
  std::string palette_text_;
  std::vector<PaletteItem> palette_items_;
  int palette_at_ = 0;
  std::unique_ptr<ProjectPicker> picker_;
  bool picker_open_ = false;
};

}  // namespace kk::gui
