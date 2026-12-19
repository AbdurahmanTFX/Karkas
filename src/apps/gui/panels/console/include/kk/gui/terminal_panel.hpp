#pragma once
// The terminal of the bottom panel (docs/adr/0077): the shell of the user in the root of the project, as in a terminal of the
// desktop. pty.cpp runs the shell, terminal.cpp keeps its screen; here it is drawn and gets the keys.
#include <memory>

#include "kk/gui/worker.hpp"

namespace kk::gui {

class State;

class TerminalPanel {
 public:
  explicit TerminalPanel(State& s) : s_(s) {}

  void draw(const Model& m);
  void pump();  // every frame: what the shell wrote goes onto its screen
  void open();  // its tab in front, with the keyboard

 private:
  struct Console;  // the shell and its screen (ADR 0077); it starts when the tab is first shown
  struct ConsoleGone {
    void operator()(Console* c) const;
  };

  State& s_;
  std::unique_ptr<Console, ConsoleGone> console_;
};

}  // namespace kk::gui
