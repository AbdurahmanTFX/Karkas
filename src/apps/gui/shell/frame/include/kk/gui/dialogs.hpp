#pragma once
// The edit dialogs: a form, the KSL diff it makes, apply (14.6); and the dialogs of notes (ADR 0038).
#include <string>

#include "kk/gui/worker.hpp"

namespace kk::gui {

class Marks;
class NoteBook;
class State;

class Dialogs {
 public:
  Dialogs(State& s, NoteBook& book, Marks& marks) : s_(s), book_(book), marks_(marks) {}

  void draw(const Model& m);        // the edits of a schema (14.6) and the preview of their cards
  void draw_notes(const Model& m);  // a new note or topic, another title, removing (ADR 0038)

 private:
  State& s_;
  NoteBook& book_;
  Marks& marks_;
  // The "Pin an instruction..." dialog of a block's context menu.
  std::string pin_dialog_text_, pin_dialog_until_, pin_dialog_msg_;
  bool pin_dialog_nested_ = false;
  std::string note_open_next_;  // a note just made: opened in the editor when the model has it
  std::string back_to_;         // the form a preview of a change came from: "Back" opens it again, filled
  char buf_name_[64] = {};
  char buf_purpose_[160] = {};
  char buf_spec_[160] = {};
  char buf_thread_[32] = "main";
  int kind_ = 1;  // leaf
  int dir_ = 0;   // in
};

}  // namespace kk::gui
