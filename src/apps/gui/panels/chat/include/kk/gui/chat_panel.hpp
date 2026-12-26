#pragma once
// The chat (ADR 0019, 0071, 0098): a conversation with the assistant, and the karkas commands a user would type; in its tile, or in
// the middle of the window while the project has no blocks.
#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "kk/gui/chat.hpp"
#include "kk/gui/chat_view.hpp"
#include "kk/gui/live_feed.hpp"
#include "kk/gui/markdown_text.hpp"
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
  struct Shown {  // what is read from an entry, once
    ChatAnswer answer;
    std::vector<std::string> next, changes, proposals;
    std::vector<ui::MdPiece> words;  // of an assistant; a command has its output
    std::vector<ui::TextSpan> spans;
  };
  [[nodiscard]] ChatScope whole() const;  // the project, or the block its tab is of
  void sync();  // cache_ and what is read from it, when the conversation or the palette changed
  [[nodiscard]] Shown read(std::size_t i) const;
  void conversation(const Model* m, bool inside_editor);
  void user_turn(const Model* m, const ChatEntry& e, float x, float col);
  void waiting_turns(const Model* m, float x, float col);  // written, but not sent yet
  void parts_of(const ChatTurn& t, float col, bool running);
  void steps_of(const std::vector<std::size_t>& steps, std::int64_t seconds, float col, bool running);
  void words_of(std::size_t i, float col);
  void answer_turn(const Model* m, const ChatTurn& t, std::size_t i, const ChatLeft& left, float col, bool last);
  void notice(const ChatEntry& e, float col, bool last);  // an error, or something the program says
  void ticket_chips(const Model* m, const std::string& id, std::string status);
  void output_text(const std::string& text, const std::vector<ui::TextSpan>& spans, float col, bool whole);
  // What a change is for; approve, reject, show, edit. asked: the message to the assistant it came of.
  void change_card(const Model* m, const std::string& id, float col, const ChatEntry* asked);
  void yes(const std::string& what, const ChatEntry& asked);  // to the assistant, which goes on
  [[nodiscard]] std::string hint(const Model* m) const;  // what the empty box says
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
  std::string scope_seen_ticket_;
  ui::WrapInput field_;
  std::uint64_t serial_ = ~0ULL;
  unsigned colors_ = 0;  // theme::version() the texts were colored with
  std::vector<ChatEntry> cache_;
  std::vector<ChatTurn> turns_;  // of cache_
  std::vector<ChatLeft> left_;   // per turn, of the assistant's ones
  std::vector<Shown> shown_;     // per entry of cache_
  bool was_inside_ = false;      // the chat was in the middle of the window
  int scroll_ = 0;               // frames in which the end of the conversation comes into view
  int tab_ = 0;                  // 0 dialog, 1 live feed of the agents
  ui::TextSelect sel_;           // mouse selection of the chat's texts
  std::vector<std::string> scope_seen_picks_;
  std::string yes_to_;  // the last change a button approved here
  int slash_at_ = 0;         // the line chosen in what "/" offers
  bool slash_open_ = false;  // the mouse is on it
};

}  // namespace kk::gui
