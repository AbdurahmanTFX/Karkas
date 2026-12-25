#pragma once
// The library (docs/adr/0096, 0103, 0108): in the side bar the ready blocks by words, topic, language and base; in a tab in the place of the
// schema the chosen one with the variants of its code, or the block somebody needs, described line by line. Each line is looked up at once;
// a model reads the whole description when it is asked to. What is taken is a change of the schema that waits for its approval.
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include "kk/gui/worker.hpp"

namespace kk::gui {

class Library;
class LibraryAccount;
class State;

class LibraryPanel {
 public:
  // `ai_lacks`: what keeps an AI from answering, "" when nothing does; `cli`: the karkas executable that asks it.
  LibraryPanel(State& s, LibraryAccount& account, std::function<std::string()> ai_lacks, std::filesystem::path cli);
  ~LibraryPanel();
  LibraryPanel(const LibraryPanel&) = delete;
  LibraryPanel& operator=(const LibraryPanel&) = delete;
  // Into the window that is open; Request::shop has to be set (State::library_shown).
  void draw_list(const Model& m, bool update_here);  // `update_here`: with the button of draw_update, where no header has it
  void draw_page(const Model& m);
  // Before both, in every frame: a block let go over the schema is taken (State::Ask::library_drop), wherever the list is by then.
  void take_dropped(const Model& m);
  void draw_update();  // a small button that brings what is new from the internet

 private:
  std::unique_ptr<Library> library_;
};

}  // namespace kk::gui
