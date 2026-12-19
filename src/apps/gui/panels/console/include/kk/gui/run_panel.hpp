#pragma once
// Build and run (ADR 0037): the green triangle and the stop square at the right of the menu bar, the Run menu, the Run tab with
// the output and the input of the program.
#include <cstdint>
#include <string>
#include <vector>

#include "kk/gui/run.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

class AiLink;
class State;
class Tiles;

class RunPanel {
 public:
  RunPanel(State& s, AiLink& ai, Tiles& tiles) : s_(s), ai_(ai), tiles_(tiles) {}

  void draw(const Model& m);  // the tab: the output and the program's input
  // The green triangle and the stop square of the menu bar: they end at `right`; returns where they start.
  float draw_buttons(const Model* m, float right, float y);
  void menu(const Model* m);
  void follow();  // starts again what was asked to, notices the end
  void stop();
  void status_item(const Model* m);  // in the status bar while a run goes on
  void start(bool build);            // a run going on is stopped and started again

 private:
  void program_line(const Model& m);  // the program and its editor
  void show_tab();
  void save_command(const std::string& command);
  [[nodiscard]] std::string status_text() const;

  State& s_;
  AiLink& ai_;
  Tiles& tiles_;
  bool restart_ = false;  // stopped to start again
  bool restart_build_ = true;
  bool was_busy_ = false;  // the run ended since the last frame: the build folder changed
  bool info_asked_ = false;
  bool edit_ = false;  // the program's editor is open
  bool edit_focus_ = false;
  std::string edit_buf_;
  std::string msg_;  // the last problem saving the program
  std::string input_;
  bool follow_ = true;        // keep the newest output in view
  float last_scroll_ = 0.0f;  // of the output, last frame
  std::uint64_t serial_ = ~0ULL;
  std::vector<RunLine> cache_;
};

}  // namespace kk::gui
