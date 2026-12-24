#pragma once
// The selected block in four tabs (docs/adr/0102): its files, the block itself (guarantees, ports, history), the conditions
// one works on it under (remarks 0064, what the agents see, pins 0059, team 0065), its card. The project when nothing is
// selected, a note with its links. Edited in place (ADR 0033): cards go through the KSL diff preview, checked and undoable.
#include <cstdint>
#include <string>
#include <vector>

#include "kk/analysis/snapshot.hpp"
#include "kk/gui/worker.hpp"  // guarantees::Sheet comes with the model
#include "kk/project/pins.hpp"
#include "kk/project/remarks.hpp"

namespace kk::gui {

class Marks;
class NoteBook;
class State;
class Tiles;

class Inspector {
 public:
  Inspector(State& s, NoteBook& book, Marks& marks, Tiles& tiles) : s_(s), book_(book), marks_(marks), tiles_(tiles) {}

  void draw(const Model& m);
  void draw_empty();  // its tile, while there is no model of the project

 private:
  void header(const Model& m, const analysis::BlockRow& b);
  void files_tab(const Model& m, const analysis::BlockRow& b);
  void block_tab(const Model& m, const analysis::BlockRow& b);
  void conditions_tab(const Model& m, const analysis::BlockRow& b);
  void overview(const Model& m);  // the project
  // The guarantees of a block, two ways: `guarantees` in words, `formulas` as formal promises.
  void promises(const Model& m, const analysis::BlockRow& b);
  // Editing in place (ADR 0033): the card as KSL text, the guarantees one by one, a ticket.
  // Cards go through the KSL diff preview (checked, undoable); tickets are checked and written.
  void card_editor(const Model& m, const analysis::BlockRow& b);
  void guarantees(const Model& m, const analysis::BlockRow& b);
  // What the parts of a block guarantee, of a group and the project ("") what the outside may rely on (docs/adr/0095).
  void formulas(const Model& m, const std::string& scope);
  void guarantee_row(const guarantees::Sheet::Give& g, const std::string& part);
  static void need_row(const std::vector<const guarantees::Sheet::Need*>& same);  // needs of several parts that say the same
  void outside_rows(const Model& m, const guarantees::Sheet& f);
  // Pins (docs/adr/0059): the list and the editor of a block's pins ("" = the project's).
  void pins_of(const std::string& block, const std::string& dir, bool group);
  // Remarks and requests of a block (docs/adr/0064).
  void remarks_of(const std::string& block);
  // Team mode (docs/adr/0065): the team of the project (members, start a team) and a block's assignment
  // with what the member gets (their workspace, the frozen boundary).
  void team_project(const Model& m);
  void team_block(const Model& m, const std::string& block);
  void note_details(const Model& m, const analysis::BlockRow& b);

  State& s_;
  NoteBook& book_;
  Marks& marks_;
  Tiles& tiles_;
  int project_tab_ = 0;
  int promises_ = 0;  // 0 in words, 1 the formal ones
  std::string card_edit_block_, card_edit_buf_, card_edit_base_;
  bool card_saved_ = false;  // sent to the preview; the editor closes when the card on disk changes
  std::string inv_edit_block_;
  std::uint64_t reading_ = 0;  // of the project, in the model that is drawn
  std::string pins_key_;       // block|version|reading of pins_shown_
  std::vector<project::PinEntry> pins_shown_;
  std::string pin_new_, pin_new_until_, pin_edit_text_, pins_msg_;
  bool pin_new_nested_ = false;
  int pin_edit_ = 0;  // P<n> being edited, 0 = none
  std::string pin_edit_block_;
  std::string team_member_new_, team_msg_;
  int team_pick_ = 0;        // the member chosen for the block
  std::string remarks_key_;  // block|version|reading of the lists shown
  std::vector<project::Remark> remarks_shown_;
  std::vector<project::BlockRequest> requests_shown_;
  std::string remark_new_, remark_reply_, remark_reply_id_, request_to_, request_text_, request_sketch_, request_reason_, remarks_msg_;
  int request_kind_ = 0;  // behaviour | contract | question
  std::vector<std::string> inv_edit_, inv_edit_base_;
  bool inv_saved_ = false;
};

}  // namespace kk::gui
