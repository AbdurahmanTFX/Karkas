#pragma once
// The activity bar and the side bar: explorer, search, schema changes or the proposals of the notes assistant, the list of the library.
#include <string>
#include <vector>

#include "kk/gui/worker.hpp"

namespace kk::gui {

class LibraryPanel;
class NoteBook;
class State;
class Tiles;

class SideBar {
 public:
  SideBar(State& s, NoteBook& book, Tiles& tiles, LibraryPanel& library) : s_(s), book_(book), tiles_(tiles), library_(library) {}

  void draw_activity_bar(const Model* m);
  void draw(const Model* m);

 private:
  void explorer(const Model& m);
  void search(const Model& m);
  void changes(const Model& m);
  std::vector<const project::Change*> changes_head(const Model& m);
  void change_row(const project::Change& c);
  void change_details(const Model& m, const project::Change& c);
  void proposals(const Model& m);  // the notes assistant's proposals (ADR 0039)

  State& s_;
  NoteBook& book_;
  Tiles& tiles_;
  LibraryPanel& library_;
  std::string filter_;      // of the tree
  std::string tree_scope_;  // the level the tree was opened to
  char search_[128] = {};
  bool change_editing_ = false;
  std::string change_edit_id_;
  std::string change_edit_buf_;
};

}  // namespace kk::gui
