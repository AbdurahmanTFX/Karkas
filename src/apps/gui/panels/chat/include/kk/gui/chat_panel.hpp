#pragma once
// The chat (ADR 0019, 0071): the karkas commands a user would type, as a conversation; in its tile, or in the middle of the
// window while the project has no blocks.
#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "kk/gui/chat.hpp"
#include "kk/gui/chat_view.hpp"
#include "kk/gui/live_feed.hpp"
#include "kk/gui/selectable.hpp"
#include "kk/gui/worker.hpp"
#include "kk/gui/wrap_input.hpp"

namespace kk::gui {

class AiLink;
class Design;
class State;
class Tiles;

class ChatPanel {
 public:
  ChatPanel(State& s, AiLink& ai, Design& design, Tiles& tiles) : s_(s), ai_(ai), design_(design), tiles_(tiles), live_(s, ai) {}

  void draw_window(const Model* m);  // its tile: the dialog (ADR 0019) or the live feed of the agents (ADR 0021)
  // The chat itself (ADR 0071): in its tile, or in the middle of the window while the project has no blocks.
  void draw(const Model* m, bool inside_editor);
  void follow_selection(const Model& m);  // what a message is about: the last block or ticket selected (ADR 0034)

 private:
  struct Shown {  // what is read from a result, once
    ChatAnswer answer;
    std::vector<std::string> next, changes, proposals;
    bool prose = false;  // an answer in words (the notes assistant), not the output of a command
    std::vector<ui::TextSpan> spans;
  };
  void sync();  // cache_ and what is read from it, when the conversation changed
  void conversation(const Model* m, bool inside_editor);
  void user_turn(const Model* m, const ChatEntry& e, float x, float col);
  void steps_of(const ChatTurn& t, float col, bool running);
  void answer_turn(const Model* m, std::size_t i, float col, bool last);
  void output_text(const std::string& text, const std::vector<ui::TextSpan>& spans, float col, bool whole);
  void change_card(const Model* m, const std::string& id, float col);  // what it is for; approve, reject, show, edit
  void input_box(const Model* m, ImVec2 at, float w, float h, bool inside_editor);
  void options_menu(bool inside_editor);
  void scope_menu(const Model* m);
  [[nodiscard]] std::string scope_name(const Model* m) const;
  void start_screen(const Model* m, ImVec2 area, ImVec2 avail, float x, float col, float box_y, float box_h, float alpha);
  float waiting_notice(float x, float y, float col, bool draw);                       // the height of the notice about MCP turns (0 = none)
  std::string blocks_title(const Model* m, const std::string& ids, bool full) const;  // "ring, dsp" for a message's scope
  bool slash_menu(ImVec2 box, float w, bool enter);

  State& s_;
  AiLink& ai_;
  Design& design_;
  Tiles& tiles_;
  LiveFeed live_;
  int mode_ = 0;  // 0 task, 1 bug
  std::string scope_seen_ticket_;
  ui::WrapInput field_;
  std::uint64_t serial_ = ~0ULL;
  unsigned colors_ = 0;  // theme::version() the outputs were colored with
  std::vector<ChatEntry> cache_;
  std::vector<ChatTurn> turns_;  // of cache_
  std::vector<Shown> shown_;     // per entry of cache_
  bool was_inside_ = false;      // the chat was in the middle of the window
  int scroll_ = 0;               // frames in which the end of the conversation comes into view
  int tab_ = 0;                  // 0 dialog, 1 live feed of the agents
  ui::TextSelect sel_;           // mouse selection of the chat's texts
  std::vector<std::string> scope_seen_picks_;
  int slash_at_ = 0;         // the line chosen in what "/" offers
  bool slash_open_ = false;  // the mouse is on it
};

}  // namespace kk::gui
