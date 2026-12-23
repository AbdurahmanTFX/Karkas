#include "kk/agents/talk.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <fmt/format.h>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "assistant_tools.hpp"
#include "kk/agents/approve.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/ticket.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/config.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::agents {

namespace {

// How much goes along with a message: a chapter of the conversation (history_of) and the list of the blocks. A client that answers through
// MCP reads one turn as one text and shows only so much of it.
struct Room {
  std::size_t chapter = 24'000;
  std::size_t blocks = 8'000;
};
constexpr Room kClientRoom = {.chapter = 8'000, .blocks = 4'000};
constexpr std::size_t kTicketText = 4'000;

constexpr const char* kHumanApproves =
    "A change of the cards (C-NNNN), the design (L0) and the interfaces (api) wait for the human. Say in a few words what would change\n"
    "and let them decide: they press Approve or Reject under your answer, or they tell you. Then kk_approve or kk_reject with their own\n"
    "words as the quote. Never decide in their place. Their yes is also the go-ahead for what it was for: start the next step at once.";
constexpr const char* kAuto =
    "The human switched on Auto: what the agents propose is approved at once and nothing waits for a yes.";

// The blocks `overview` does not show, each with its purpose, as many levels as there is room for: enough to find the place of most
// questions without a call.
std::string block_list(const project::Schema& s, const std::string& overview, std::size_t room) {
  int deepest = 0;
  for (const auto& b : s.blocks) deepest = std::max(deepest, project::block_level(b.id));
  for (int level = deepest; level > 0; --level) {
    std::string out;
    for (const auto& b : s.blocks) {
      if (project::block_level(b.id) <= level && !base::contains(overview, "\n" + b.id + " ")) out += fmt::format("{} — {}\n", b.id, b.purpose.value);
    }
    if (out.size() <= room) return (out.empty() ? "" : "The other blocks:\n") + out + (level < deepest ? "(there are more inside the groups)\n" : "");
  }
  return {};
}

// What stays the same from message to message.
std::string about_project(Desk& desk, const project::Schema& s, std::size_t room) {
  const auto overview = analysis::Views(*desk.idx).overview();
  return overview + "\n" +
         (s.blocks.empty() ? "The project has no blocks yet. Talk over what it shall be; when the human wants it built, kk_design starts the architect.\n"
                           : block_list(s, overview, room));
}

// What became of the last changes of the cards: a change may have been decided by a button since it was talked about.
std::string last_decided(const Desk& desk, const std::string& just_now) {
  constexpr std::size_t kLast = 3;
  std::vector<std::string> out;
  const auto all = desk.changes.list().value_or(std::vector<project::Change>{});
  for (auto c = all.rbegin(); c != all.rend() && out.size() < kLast; ++c) {
    if (c->status.value != "pending" && c->id != just_now) out.push_back(fmt::format("{} was {}: {}\n", c->id, c->status.value, base::truncate_utf8(c->reason.value, 100)));
  }
  return base::join(out, "");
}

// The message, after what holds at this moment. approved: what its button has approved, as the step says it.
std::string with_state(Desk& desk, const TalkOptions& o, const project::Schema& s, const std::string& message, const std::string& approved) {
  std::string state = analysis::Views(*desk.idx).now(true) + last_decided(desk, o.approve);
  for (const auto& id : project::scope_blocks(o.scope)) {
    const auto* b = s.find(id);
    state += fmt::format("The human selected the block {}{}: the message may be about it, and work you start stays inside what is selected.\n", id,
                         b != nullptr ? " (" + b->purpose.value + ")" : std::string());
  }
  if (!o.ticket.empty()) {
    const auto text = base::read_file(desk.tickets.file(o.ticket));
    state += fmt::format("The human writes about the ticket {}:\n{}\n", o.ticket, text ? base::truncate_utf8(*text, kTicketText) : "(there is no such ticket)");
  }
  if (!approved.empty()) state += fmt::format("The human approved {} with this message, it is done:\n{}", o.approve, approved);
  return "[Karkas: how things stand now, for your information; nobody asks you to work on it.\n" + state + "]\n\n" + message;
}

// The changes of the cards that wait for the human.
std::set<std::string> waiting(const Desk& desk) {
  std::set<std::string> out;
  if (const auto all = desk.changes.list()) {
    for (const auto& c : *all) {
      if (c.status.value == "pending") out.insert(c.id);
    }
  }
  return out;
}

// What the human can decide or start now is said by the program, whatever the words of the answer are: the window makes its buttons of it.
void say_what_waits(Desk& desk, const std::set<std::string>& before, const std::string& last_step) {
  for (const auto& id : waiting(desk)) {
    if (!before.contains(id)) desk.say(fmt::format("{0} needs human approval (karkas approve {0})", id));
  }
  for (const auto& line : base::split(last_step, '\n')) {
    for (const std::string_view mark : {"next: ", "then: "}) {
      const auto at = line.find(mark);
      if (at == std::string::npos || line.find("karkas ", at) == std::string::npos) continue;
      desk.say("next: " + line.substr(at + mark.size()));
      break;
    }
  }
}

// An answer about notes ends with two lines of the program when something is proposed: they are said like all that waits, and the words
// of the assistant stay alone.
std::string only_words(Desk& desk, const std::string& text) {
  const auto lines = base::split(base::trim(text), '\n');
  if (lines.size() < 3) return text;
  const auto& proposal = lines[lines.size() - 2];
  const auto& then = lines.back();
  if (!proposal.starts_with("proposal N-") || !(then.starts_with("next: karkas proposal ") || then.starts_with("auto: "))) return text;
  desk.say(proposal);
  desk.say(then);
  return base::join({lines.begin(), lines.end() - 2}, "\n") + "\n";
}

std::string why_no_answer(const AgentResult& r) {
  if (r.outcome == "error") return "the AI of the chat did not answer: " + r.error;
  if (r.outcome == "refusal") return "the AI of the chat refused to answer";
  if (r.outcome == "end_turn") return "the AI of the chat gave an empty answer";
  return fmt::format("the assistant came to no answer within its limits ({}); ask again or in smaller steps", r.outcome);
}

}  // namespace

Result<std::string> talk(Desk& desk, const TalkOptions& options) {
  const std::string message(base::trim(options.message));
  if (message.empty()) return kk::fail("talk", "an empty message");
  const auto tier = desk.cfg.assistant_tier();
  const auto* model = desk.cfg.tier(tier);
  const Room room = desk.cfg.mcp() || (model != nullptr && model->is_mcp()) ? kClientRoom : Room{};
  auto before = history_of(options.before, room.chapter);
  std::string approved;
  if (!options.approve.empty()) {
    auto r = approve(desk, options.approve);
    if (!r) return std::unexpected(r.error());
    approved = std::move(*r);
    desk.say(approved.substr(0, approved.find('\n')));
  }
  const auto s = desk.schema();
  if (!s) return std::unexpected(s.error());
  if (project::is_notes_project(s->project)) {
    return notes(desk, message, options.scope, std::move(before)).transform([&desk](const std::string& text) { return only_words(desk, text); });
  }

  AgentSpec spec;
  spec.role = Role::Assistant;
  spec.role_name = "assistant";
  spec.tier = tier;
  spec.system_text = desk.prompt("assistant", {{"approvals", desk.cfg.auto_approve ? kAuto : kHumanApproves}});
  spec.context_text = about_project(desk, *s, room.blocks);
  spec.history = std::move(before);
  spec.task_text = with_state(desk, options, *s, message, approved);
  spec.converses = true;
  spec.max_steps = desk.cfg.max_steps_assistant;
  spec.max_tokens = desk.cfg.max_tokens_per_run;
  spec.timeout = std::chrono::seconds(desk.cfg.run_timeout_s);

  const auto waited = waiting(desk);
  AssistantTools tools(desk, options, *s);
  const auto r = desk.run(spec, tools);
  say_what_waits(desk, waited, tools.last_step().empty() ? approved : tools.last_step());
  desk.say_spent(r);
  if (r.outcome == "cancelled") return kk::fail("cancelled", "stopped");
  if (r.outcome != "answer") return kk::fail("talk", why_no_answer(r));
  return std::string(base::trim(r.final_text)) + "\n";
}

}  // namespace kk::agents
