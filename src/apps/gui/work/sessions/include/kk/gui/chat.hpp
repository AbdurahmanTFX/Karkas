#pragma once
// The chat of karkas-gui (docs/adr/0019, 0098). What is written goes to the assistant: `karkas talk "<text>"`, the AI of the
// settings, which answers in words or has the work done by the agents of Karkas. "/<command>" is that karkas command as a user would
// type it, "/tester <text>" a request for one agent. Each runs as a child process of the GUI; its progress lines stream into the
// chat; Stop sends SIGINT (agents end gracefully, a ticket stays open), Kill ends the command's process group. The conversation is
// kept in .karkas/chat.jsonl (kk/project/conversation.hpp, not in git); tickets, journals and karkas.log are never touched.
#include <sys/types.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "kk/project/conversation.hpp"

namespace kk::project {
struct Config;
}  // namespace kk::project

namespace kk::models {
struct DiscoverOptions;
}  // namespace kk::models

namespace kk::gui {

// What a message is about (docs/adr/0034): the whole project (the orchestrator decides where), one block or
// several (the request stays inside them, docs/adr/0072), or one ticket (the message is added to it).
struct ChatScope {
  enum class Kind { Project, Block, Ticket };
  Kind kind = Kind::Project;
  std::string id;  // block ids separated by ", ", or the ticket id
  [[nodiscard]] std::string str() const;  // "" | "block <id>" | "ticket <id>" (kept with the message)
  bool operator==(const ChatScope&) const = default;
};

using ChatEntry = project::ConversationLine;

// "/tester cover the overrun": the agent a message names and what it is asked (docs/adr/0072); `agent` is empty when
// it names none. The words work in Russian too.
struct NamedAgent {
  std::string agent;  // worker | tester | architect
  std::string text;
};
NamedAgent named_agent(const std::string& text);

// "serve the karkas agents": what an MCP client is told so that it answers the agents. Written in this chat it is the
// user's yes to a client started for them (Chat::serve_agents), never a task.
inline constexpr const char* kServeRequest = "serve the karkas agents";
// Messages of the chat with parts filled in ({}): kept in English in chat.jsonl, translated when shown (tr_filled).
inline constexpr const char* kStartsMsg = "{} starts and answers the waiting agents";
inline constexpr const char* kStartMsg = "{} start and answer the waiting agents";
inline constexpr const char* kWaitForMsg = "the agents wait for {}: tell it there: {}";
inline constexpr std::array<const char*, 3> kFilledMessages = {kStartsMsg, kStartMsg, kWaitForMsg};
bool is_serve_request(std::string_view text);

// What "/" offers while its first word is typed: the agents, then commands that are used by hand.
struct SlashItem {
  std::string word;   // without the slash
  std::string about;  // English; the window translates it
  bool agent = false;
};
std::vector<SlashItem> slash_items(const std::string& text, bool notes = false);

// The karkas arguments of a message: talk "<text>" with what it is about (`--block <ids>` or `--ticket <id>`).
// "/tester <text>" → task --agent tester "<text>" inside the blocks, or a message to the ticket; "/task <text>", "/debug <text>"
// → a ticket at once; "/<command> args..." → that command whatever the scope (quotes keep spaces). Empty with `error` set for
// an empty message or a command the chat does not run. notes: a notes project has one assistant and no agents to name.
std::vector<std::string> chat_command(const std::string& text, std::string* error, const ChatScope& scope = {}, bool notes = false);
// "T-0004" from "created T-0004" / "@ticket T-0004 ..."; "" when the line names none.
std::string ticket_in(const std::string& line);
// The model of the last agent that worked on a ticket (`model=` of its trail, as its text is shown); "" = none ran.
std::string last_ticket_model(const std::string& ticket_text);
// The models the agents go to now ([roles] or [mcp.roles], [levels], [blocks] of the mode), sorted, without "auto".
std::vector<std::string> current_models(const project::Config& cfg);
// True when `model` (last_ticket_model) is no model the agents may go to now: the AI was changed since (ADR 0081).
bool ai_changed(const std::string& model, const project::Config& cfg);
// Change ids (C-NNNN) named in a text, in order, without repeats.
std::vector<std::string> changes_in(const std::string& text);
// The karkas CLI next to karkas-gui (build tree or install), else "karkas" from PATH.
std::filesystem::path find_karkas_cli();

class Chat {
 public:
  // `cli`: the karkas executable (tests pass a fake one); `wake` redraws the GUI.
  Chat(std::filesystem::path root, std::filesystem::path cli, std::function<void()> wake);
  ~Chat();  // a running command is stopped (SIGINT, then killed after a few seconds)
  Chat(const Chat&) = delete;
  Chat& operator=(const Chat&) = delete;

  // Runs the command of a message, or keeps it until the one that runs has ended (waiting()). False (with an Error entry) when
  // there is no such command or it cannot start.
  bool send(const std::string& text, const ChatScope& scope = {});
  // The human's yes by a button under an answer: the program approves `what` (L0, api, C-NNNN), then the assistant reads `words` and
  // goes on with what it was for (docs/adr/0098).
  bool approve(const std::string& what, const std::string& words, const ChatScope& scope = {});
  // What was written while another message was worked on, in order; tick() (every frame) sends the next of it once nothing runs. It is
  // kept when the window closes (docs/adr/0099): in the next one it is held, and goes out when the human says so.
  struct Waiting {
    std::string text;
    bool held = false;
  };
  [[nodiscard]] std::vector<Waiting> waiting() const;
  void let_go(std::size_t i);  // waiting()[i] is held no more
  [[nodiscard]] bool has(std::string_view text) const;  // this message is worked on or waits: a button pressed twice sends it once
  void tick();
  std::string take_back(std::size_t i);  // the text of waiting()[i], which goes out no more
  // The user's yes to a headless client answering the agents that wait for an MCP client, where none starts by itself
  // (docs/adr/0075, 0076): also while a command runs, since that command is what waits. False (with an Error or Info
  // entry) when there is nobody to start or nothing waits. send() does it for a message that is_serve_request().
  bool serve_agents();
  // A notes project: messages go to the notes assistant (docs/adr/0039).
  void set_notes(bool on) { notes_ = on; }
  // Where serve_agents() looks for the clients it may start (docs/adr/0076); default: this machine. Tests give a home
  // of their own.
  void set_discover(const models::DiscoverOptions& d);
  void stop();  // SIGINT: like Ctrl+C in a terminal
  void kill();  // SIGKILL to the whole process group of the command
  [[nodiscard]] bool busy() const;  // until the answer is there or the command has ended
  // Seconds since stop() while the command still runs; nullopt when not stopping.
  [[nodiscard]] std::optional<double> stopping_for() const;
  [[nodiscard]] std::string current_ticket() const;
  [[nodiscard]] std::uint64_t serial() const;  // changes with every new entry
  [[nodiscard]] std::vector<ChatEntry> entries() const;
  void look_again();  // another window or tab of this project may have written into the conversation
  void clear();  // forgets the conversation (chat.jsonl) and what waits in it
  // Blocks until the command ends (tests); false on timeout.
  bool wait(std::chrono::milliseconds timeout);

 private:
  struct Message {
    std::string text;
    ChatScope scope;
    std::string approve;  // what a button approves with it
    bool held = false;    // a window that is gone has left it
  };
  bool send(Message m);
  bool start(const Message& m);
  void take_left();          // what a window that is gone has left
  void keep_unsent() const;  // what waits, for the next window
  void add(ChatEntry e);
  void add_locked(ChatEntry e);
  void reader(int out_fd, int err_fd, pid_t pid);
  std::filesystem::path root_, cli_;
  std::function<void()> wake_;
  mutable std::mutex mu_;
  std::vector<ChatEntry> entries_;
  std::uint64_t serial_ = 0;
  pid_t pid_ = 0;
  std::shared_ptr<void> child_;  // Windows: the base::win::Child of the command (docs/adr/0046)
  std::vector<Message> unsent_;
  std::string running_;  // the message the command runs for
  bool busy_ = false;
  bool runs_ = false;  // the command, also after its answer: a client that gave it takes a moment to end (docs/adr/0098)
  bool talks_ = false;  // it is the assistant
  std::optional<std::chrono::steady_clock::time_point> stop_at_;
  std::string ticket_;
  bool quit_ = false;  // the GUI is closing: the reader stops waiting
  bool notes_ = false;
  std::shared_ptr<const models::DiscoverOptions> discover_;
  std::thread thread_;
};

}  // namespace kk::gui
