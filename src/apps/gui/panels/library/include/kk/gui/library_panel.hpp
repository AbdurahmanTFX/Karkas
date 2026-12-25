#pragma once
// The library (docs/adr/0096, 0103), a tab in the place of the schema: on the left the ready blocks by words, topic, language and base; on
// the right the chosen one with the variants of its code, or the block somebody needs, described line by line. Each line is looked up at
// once; a model reads the whole description when it is asked to. What is taken is a change of the schema that waits for its approval.
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include "kk/gui/worker.hpp"

namespace kk::gui {

class Library;
class State;

class LibraryPanel {
 public:
  // `ai_lacks`: what keeps an AI from answering, "" when nothing does; `cli`: the karkas executable that asks it.
  LibraryPanel(State& s, std::function<std::string()> ai_lacks, std::filesystem::path cli);
  ~LibraryPanel();
  LibraryPanel(const LibraryPanel&) = delete;
  LibraryPanel& operator=(const LibraryPanel&) = delete;
  void draw(const Model& m);  // in the window that is open; Request::shop has to be set

 private:
  std::unique_ptr<Library> library_;
};

}  // namespace kk::gui
