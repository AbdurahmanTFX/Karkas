#pragma once
// The tabs under the schema, each a tile of its own: tickets, agents, build and tests, costs, problems, and the two consoles.
#include <cstdint>
#include <functional>
#include <map>
#include <string>

#include "kk/gui/worker.hpp"

namespace kk::gui {

class AiLink;
class RunPanel;
class State;
class TerminalPanel;
class Tiles;

class BottomPanel {
 public:
  BottomPanel(State& s, AiLink& ai, Tiles& tiles, RunPanel& run, TerminalPanel& terminal)
      : s_(s), ai_(ai), tiles_(tiles), run_(run), terminal_(terminal) {}

  void draw(const Model& m);

 private:
  void ticket_editor(const Model& m, const std::string& id);
  void tickets_tab(const Model& m);
  // The graph of tickets (docs/adr/0063): how many are ready, and what each waiting one waits for.
  void refresh_ticket_graph(const Model& m);
  void agents_tab(const Model& m);
  void tests_tab(const Model& m);
  void costs_tab(const Model& m);
  void drift_tab(const Model& m);
  // "Clear" (with a confirmation) and "Restore (N)" at the right of a panel's first line.
  void panel_actions(const char* key, int shown, int hidden, const std::function<void()>& clear_all, const std::function<void()>& restore);
  void interrupt_process(int pid);  // SIGINT, like Ctrl+C in the terminal of the command

  State& s_;
  AiLink& ai_;
  Tiles& tiles_;
  RunPanel& run_;
  TerminalPanel& terminal_;
  std::uint64_t graph_serial_ = ~0ULL;
  int ready_count_ = 0;
  std::map<std::string, std::string> waits_for_;  // ticket → "T-0001, T-0002"
  std::string ticket_edit_id_, ticket_edit_buf_;
  std::uint64_t ticket_edit_seen_ = 0;
  bool ticket_edit_wait_ = false;
  std::map<int, double> interrupted_;  // pid → time SIGINT was sent (Kill appears after a while)
};

}  // namespace kk::gui
