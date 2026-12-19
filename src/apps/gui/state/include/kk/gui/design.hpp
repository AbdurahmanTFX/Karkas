#pragma once
// Prototype mode (ADR 0035): the sketch of blocks and dependencies the human draws on a level, kept in .karkas/prototype.json.
#include <filesystem>
#include <set>
#include <string>

#include "kk/agents/prototype.hpp"
#include "kk/gui/history.hpp"

namespace kk::gui {

class State;

class Design {
 public:
  explicit Design(State& s);

  // What is drawn; whoever changes it calls remember() before and save() after.
  agents::Sketch sketch;
  std::string msg;                   // the last problem or what was done
  std::set<std::string> placed;      // sketch blocks the canvas has put in their places
  std::set<std::string> positioned;  // realized blocks given the sketch's place once
  [[nodiscard]] bool here() const;   // design mode is on and the level shown is the one the sketch is drawn on
  void remember();                   // before a change of the sketch
  void add_block_here();             // "+", Add block: a block of the schema, in design mode one of the sketch
  void undo();
  [[nodiscard]] bool can_undo() const { return !undo_.empty(); }
  void reload();  // when the file on disk is another one: the engine writes it too
  void save();
  void set(bool on);

 private:
  void load();

  State& s_;
  std::filesystem::file_time_type mtime_{};  // of prototype.json as we last read or wrote it
  History<agents::Sketch> undo_;             // the sketch before its last changes (Undo in design mode)
};

}  // namespace kk::gui
