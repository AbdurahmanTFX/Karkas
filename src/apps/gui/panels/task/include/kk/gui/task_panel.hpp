#pragma once
// What the AI of the user is at (docs/adr/0123), in mode tool: it works in its own chat, here is what it changed, what the last check
// said, what waits for a word of the user, and the way back. In the place of the chat, and in the middle of the window while the project
// has no blocks.
#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>

#include "kk/gui/worker.hpp"

namespace kk::gui {

class AiLink;
class State;
class Tiles;

class TaskPanel {
 public:
  // `karkas`: the program that checks whether the work is done.
  TaskPanel(State& s, AiLink& ai, Tiles& tiles, std::filesystem::path karkas) : s_(s), ai_(ai), tiles_(tiles), karkas_(std::move(karkas)) {}

  void draw_window(const Model* m);  // its tile
  void draw(const Model& m, bool inside_editor);

 private:
  void greeting(const Model& m, float width);
  void clients();
  void changed(const Model& m);
  void verdict(const Model& m);
  void waiting(const Model& m);
  void ways_back(const Model& m);
  void ask_back(const Model& m);  // the question before the project goes back

  State& s_;
  AiLink& ai_;
  Tiles& tiles_;
  const std::filesystem::path karkas_;
  std::string back_to_;         // the snapshot the question is about; "" = none is asked
  bool all_snapshots_ = false;  // not only the newest ones
  bool met_ = false;            // the project was shown once
  bool was_inside_ = false;     // it stood in the place of the schema of an empty project
};

}  // namespace kk::gui
