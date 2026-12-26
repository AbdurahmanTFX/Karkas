#include "assistant_tools.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <expected>
#include <fmt/format.h>
#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/agents/approve.hpp"
#include "kk/agents/design.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/implement.hpp"
#include "kk/agents/reading_tools.hpp"
#include "kk/agents/talk.hpp"
#include "kk/agents/ticket.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/project/conversation.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

constexpr std::size_t kMostText = std::size_t{48} * 1024;  // of one result

ToolOutcome ok(std::string s) { return {.content = std::move(s)}; }
ToolOutcome err(std::string s) { return {.content = std::move(s), .is_error = true}; }

json text(const char* what) { return {{"type", "string"}, {"description", what}}; }

// What counts when a quote is compared: letters and digits, a blank between two words and around all of them.
std::string plain(std::string_view s) {
  std::string out = " ";
  for (const char c : s) {
    const auto b = static_cast<unsigned char>(c);
    if (b >= 0x80 || std::isalnum(b) != 0) {
      out += b < 0x80 ? static_cast<char>(std::tolower(b)) : c;
    } else if (out.back() != ' ') {
      out += ' ';
    }
  }
  if (out.back() != ' ') out += ' ';
  return out;
}

// What a text names of all that can wait for the human: L0, api, C-NNNN.
std::set<std::string> things_in(const std::string& text) {
  std::set<std::string> out;
  const auto words = base::split_ws(plain(text));
  for (std::size_t i = 0; i < words.size(); ++i) {
    if (words[i] == "l0") out.insert("L0");
    if (words[i] == "api") out.insert("api");
    if (words[i] != "c" || i + 1 == words.size()) continue;
    const auto& number = words[i + 1];
    if (number.size() >= 4 && std::ranges::all_of(number, [](char c) { return c >= '0' && c <= '9'; })) out.insert("C-" + number);
  }
  return out;
}

// What a call is about, for the line the human sees while it runs.
std::string about(const json& in) {
  for (const char* key : {"block", "path", "name", "id", "text", "pattern", "task", "part", "what"}) {
    if (const auto v = base::json_str(in, key); !v.empty()) return " " + base::truncate_utf8(base::replace_all(v, "\n", " "), 80);
  }
  return {};
}

const std::string kBlocks = "where the work begins: a block, or several separated by commas; the agents go on to others when it needs them. Leave it out when you are not "
                            "sure where it belongs. That only certain blocks may change is the human's to say: then write it into the text";
const std::string kAgent = "worker, tester or architect, only when the human named one of them";
const std::string kWords = "the human's own words that say so, copied from this conversation";

// The commands of the chat that are no tool of their own.
const std::set<std::string>& commands() {
  static const std::set<std::string> all = {"adapt", "ask", "change", "check", "cost", "hub", "import", "now", "pin", "proposal", "remark", "request", "spec", "team", "test", "ticket", "view"};
  return all;
}

// The tool that does what the command does, "" when there is none.
std::string own_tool(const std::vector<std::string>& args) {
  static const std::map<std::string, std::string> all = {{"task", "kk_task"},     {"debug", "kk_debug"},         {"design", "kk_design"},
                                                         {"expand", "kk_expand"}, {"implement", "kk_implement"}, {"approve", "kk_approve"}};
  if (const auto it = all.find(args[0]); it != all.end()) return it->second;
  if (args.size() < 2) return {};
  if (args[0] == "ticket" && args[1] == "run") return "kk_ticket_run";
  if (args[0] == "change" && args[1] == "reject") return "kk_reject";
  return {};
}

// A command that settles something in place of the human, sends something out, or changes or costs much at once.
bool settles(const std::vector<std::string>& args) {
  static const std::set<std::string> many = {"adapt", "hub", "import", "proposal", "request", "team"};
  static const std::set<std::string> formulas = {"import", "link", "mark", "prove"};  // a model is asked about part after part
  static const std::set<std::string> looks = {"list", "show", "status", "paths", "verify", "projects", "members", "submissions"};
  if (std::ranges::any_of(args, [](const std::string& a) { return a == "--help" || a == "-h" || a == "--dry-run"; })) return false;
  const std::string verb = args.size() > 1 ? args[1] : std::string();
  if (many.contains(args[0])) return !looks.contains(verb);
  return (args[0] == "ticket" && (verb == "close" || verb == "run-ready")) || (args[0] == "pin" && verb == "rm") || (args[0] == "spec" && formulas.contains(verb));
}

}  // namespace

AssistantTools::AssistantTools(Desk& desk, const TalkOptions& options, const project::Schema& schema)
    : desk_(desk), o_(options), files_(reading_tools(schema)) {
  add("kk_task", "Have something made or changed: a ticket for the agents of Karkas (orchestrator, workers, testers). Returns with its result when it is done.",
      {{"text", text("the task, standing alone: what shall be different afterwards, what was decided and why, the blocks and files that matter, how one sees that it works")},
       {"block", text(kBlocks.c_str())},
       {"agent", text(kAgent.c_str())}},
      {"text"}, [this](const json& in) -> Result<std::string> {
        const auto where = bounded(base::json_text(in, "block"));
        if (!where) return std::unexpected(where.error());
        const auto what = base::json_text(in, "text"), agent = base::json_text(in, "agent");
        const auto s = desk_.schema();
        const bool unknown = !agent.empty() && !project::is_ticket_agent(agent);  // task() says so
        if (!o_.scope.empty() || where->empty() || unknown || !s || project::is_notes_project(s->project)) return task(desk_, what, *where, agent);
        // Its own guess of the place is no limit the human set: a ticket held in it came back again and again for the block beside it (bugs.txt 35).
        const auto begin = project::checked_scope(*where, *s);
        if (!begin) return std::unexpected(begin.error());
        const auto t = desk_.tickets.create(project::TicketKind::Feature, "assistant", what, {}, *begin, agent);
        if (!t) return std::unexpected(t.error());
        desk_.say("created " + t->id);
        return run_ticket(desk_, t->id);
      });
  add("kk_debug", "Have something that does not work found and repaired: a bug ticket for the agents. Returns with its result when it is done.",
      {{"symptom", text("what happens and what should happen, standing alone")},
       {"facts", {{"type", "array"}, {"items", {{"type", "string"}}}, {"description", "what is known for certain: when it happens, an error text, a failing test"}}},
       {"block", text(kBlocks.c_str())},
       {"agent", text(kAgent.c_str())}},
      {"symptom"}, [this](const json& in) -> Result<std::string> {
        const auto where = bounded(base::json_text(in, "block"));
        if (!where) return std::unexpected(where.error());
        std::vector<std::string> facts;
        if (in.contains("facts") && in["facts"].is_array()) {
          for (const auto& f : in["facts"]) facts.push_back(f.is_string() ? f.get<std::string>() : f.dump());
        }
        return debug(desk_, base::json_text(in, "symptom"), facts, o_.scope.empty() && !where->empty() ? "assistant" : "human", *where, base::json_text(in, "agent"));
      });
  add("kk_ticket_run", "Go on with a ticket there is, also a closed one when the human has something to add. Returns with its result when it is done.",
      {{"id", text("T-NNNN")},
       {"note", text("what the human adds to it, standing alone")},
       {"force", {{"type", "boolean"}, {"description", "run it although nothing changed since it stopped; only when it was refused for that and the human wants it"}}},
       {"agent", text(kAgent.c_str())}},
      {"id"}, [this](const json& in) -> Result<std::string> {
        const auto id = base::json_text(in, "id");
        if (desk_.tickets.load(id)) desk_.say(id + ": the work goes on");
        return run_ticket(desk_, id, in.contains("force") && in["force"].is_boolean() && in["force"].get<bool>(), base::json_text(in, "note"), base::json_text(in, "agent"));
      });
  add("kk_design", "The architect designs the top level of a new project from its idea; in a project with blocks it changes their cards.",
      {{"idea", text("all you agreed on: what it is for and for whom, what it does, its language, its look; in a project with blocks: what to change in the cards")}}, {"idea"},
      [this](const json& in) -> Result<std::string> {
        if (const auto where = bounded("root"); !where) return std::unexpected(where.error());
        return design(desk_, base::json_text(in, "idea"), nullptr);
      });
  add("kk_expand", "The architect designs the blocks inside a group, or the interface of a leaf.", {{"block", text("a block, or all")}}, {"block"},
      [this](const json& in) -> Result<std::string> {
        const auto block = bounded(base::json_text(in, "block"));
        if (!block) return std::unexpected(block.error());
        return expand(desk_, *block, *block == "all", nullptr);
      });
  add("kk_implement", "Testers and workers write the code of blocks whose design is approved.", {{"target", text("a block, or all")}}, {"target"},
      [this](const json& in) -> Result<std::string> {
        const auto target = bounded(base::json_text(in, "target"));
        if (!target) return std::unexpected(target.error());
        return implement(desk_, *target);
      });
  add("kk_approve", "Approve what waits for the human, on their word.",
      {{"what", text("L0 (the design of the top level), api (the interfaces) or a change C-NNNN")}, {"block", text("with api: only this block and what is inside")}, {"words", text(kWords.c_str())}},
      {"what"}, [this](const json& in) -> Result<std::string> {
        if (!desk_.cfg.auto_approve) {
          if (const auto q = quoted(in, base::json_text(in, "what")); !q) return std::unexpected(q.error());
          desk_.say(fmt::format("approves {} on the words \"{}\"", base::json_text(in, "what"), base::trim(base::json_text(in, "words"))));
        }
        return approve(desk_, base::json_text(in, "what"), base::json_text(in, "block"));
      });
  add("kk_reject", "Reject a change that waits for the human, on their word.", {{"id", text("C-NNNN")}, {"words", text(kWords.c_str())}}, {"id"}, [this](const json& in) -> Result<std::string> {
    const auto id = base::json_text(in, "id");
    if (!desk_.cfg.auto_approve) {
      if (const auto q = quoted(in, id); !q) return std::unexpected(q.error());
    }
    return reject(desk_, id);
  });
}

void AssistantTools::add(const std::string& name, const std::string& description, const json& properties, const std::vector<std::string>& required,
                         std::function<Result<std::string>(const json& in)> run) {
  const json schema = {{"type", "object"}, {"properties", properties}, {"required", required}};
  steps_.push_back({{name, description, schema.dump()}, std::move(run)});
}

std::vector<Tool> AssistantTools::tools() const {
  std::vector<Tool> out;
  out.reserve(steps_.size() + o_.tools.size() + 4);
  for (const auto& s : steps_) out.push_back(s.tool);
  if (o_.command) {
    const json schema = {{"type", "object"},
                         {"properties",
                          {{"args", {{"type", "array"}, {"items", {{"type", "string"}}}, {"description", "the words of the command: [\"cost\", \"--by\", \"ticket\"]"}}},
                           {"words", text("for a command that settles something for the human, sends something out, or changes or costs much at once: the human's own words that ask for it, copied from this conversation")}}},
                         {"required", {"args"}}};
    out.push_back({"kk_command", "Run another command of Karkas and get what it prints: " + base::join({commands().begin(), commands().end()}, ", ") + ".", schema.dump()});
  }
  std::ranges::move(files_->tools(), std::back_inserter(out));
  for (const auto& t : o_.tools) {
    if (std::ranges::find(out, t.name, &Tool::name) == out.end()) out.push_back(t);
  }
  return out;
}

ToolOutcome AssistantTools::call(const ToolCall& c) {
  const auto from = std::chrono::steady_clock::now();
  auto out = answer(c);
  out.held = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - from);
  if (out.content.size() > kMostText) out.content = base::truncate_utf8(out.content, kMostText) + "\n... (cut here)";
  return out;
}

ToolOutcome AssistantTools::answer(const ToolCall& c) {
  const auto in = c.input_json.empty() ? json::object() : json::parse(c.input_json, nullptr, false);
  if (!in.is_object()) return err("the input is no JSON object");
  if (const auto s = std::ranges::find(steps_, c.name, [](const Step& x) { return x.tool.name; }); s != steps_.end()) {
    auto r = s->run(in);
    last_step_ = r ? *r : std::string();
    return r ? ok(std::move(*r)) : err(r.error().message);
  }
  if (c.name == "kk_command" && o_.command) return command(in);
  const auto known = [&](const std::vector<Tool>& all) { return std::ranges::find(all, c.name, &Tool::name) != all.end(); };
  const bool file = known(files_->tools());
  if (!file && (!o_.use || !known(o_.tools))) return err("unknown tool " + c.name);
  desk_.say(c.name + about(in));
  return file ? files_->call(c) : o_.use(c);
}

ToolOutcome AssistantTools::command(const json& in) {
  std::vector<std::string> args;
  if (in.contains("args") && in["args"].is_array()) {
    for (const auto& a : in["args"]) args.push_back(a.is_string() ? a.get<std::string>() : a.dump());
  }
  if (!args.empty() && args[0] == "karkas") args.erase(args.begin());
  if (args.empty()) return err("args: the words of a command, for example [\"cost\"]");
  if (args[0].starts_with('/')) args[0].erase(0, 1);
  if (const auto own = own_tool(args); !own.empty()) return err("this is the tool " + own);
  if (!commands().contains(args[0])) return err(fmt::format("no command {}: there are {}", args[0], base::join({commands().begin(), commands().end()}, ", ")));
  if (std::ranges::any_of(args, [](const std::string& a) { return a == "-C" || a.starts_with("--project"); })) return err("the project is this one: leave its folder out");
  if (settles(args)) {
    if (const auto q = quoted(in); !q) return err(q.error().message);
  }
  desk_.say(base::truncate_utf8("karkas " + base::join(args, " "), 160));
  auto out = o_.command(args);
  desk_.reindex();  // it may have written cards or code
  return out;
}

void AssistantTools::said(const std::string& words) {
  if (o_.said) o_.said(words);
}

Result<std::string> AssistantTools::bounded(const std::string& asked) const {
  if (o_.scope.empty()) return asked;
  if (asked.empty()) return o_.scope;
  const auto allowed = project::scope_blocks(o_.scope);
  for (const auto& b : project::scope_blocks(asked)) {
    if (!project::in_scope(allowed, b)) return kk::fail("talk", fmt::format("the human selected {}: {} lies outside of it. Ask them before anything else changes", o_.scope, b));
  }
  return asked;
}

VoidResult AssistantTools::quoted(const json& in, const std::string& what) const {
  const auto words = plain(base::json_text(in, "words"));
  if (words.size() < 3) return kk::fail("talk", "this is for the human to decide. words: what they wrote that says so, copied from this conversation");
  const auto meant = things_in(what);
  std::string other;   // the words are there, but about something else
  bool early = false;  // or from before it waited for them
  const auto wrote = [&](const std::string& t, bool was_there) {
    if (!base::contains(plain(t), words)) return false;
    const auto about = things_in(t);
    if (about.empty() || meant.empty()) {
      early = early || !was_there;
      return was_there;
    }
    const bool fits = std::ranges::any_of(meant, [&](const std::string& m) { return about.contains(m); });
    if (!fits) other = base::join({about.begin(), about.end()}, ", ");
    return fits;
  };
  if (wrote(o_.message, true)) return {};
  // An earlier "yes" is one to what the conversation had named by then, until the program asks for it anew (the design changed again); to a
  // command, when it is the last thing they wrote before this message.
  using Line = project::ConversationLine;
  const auto by_human = [](const Line& l) { return l.kind == Line::Kind::User && l.mode != "command"; };
  const auto last = std::ranges::find_if(o_.before.rbegin(), o_.before.rend(), by_human);
  bool named = false;
  bool yes = false;
  for (const auto& l : o_.before) {
    const bool names = std::ranges::any_of(things_in(l.text), [&](const std::string& t) { return meant.contains(t); });
    if (by_human(l)) {
      yes = wrote(l.text, meant.empty() ? &l == &*last : named) || yes;
    } else if (names && yes && l.kind != Line::Kind::Said && l.mode != "talk") {
      yes = false;
      early = true;
    }
    named = named || names;
  }
  if (yes) return {};
  if (!other.empty()) return kk::fail("talk", fmt::format("the human wrote that about {}, not about {}. Tell them what waits and let them decide", other, what));
  if (early && !meant.empty()) return kk::fail("talk", fmt::format("the human wrote that before {} waited for them. Tell them what waits and let them decide", what));
  if (early) return kk::fail("talk", "the human wrote that some time ago. This is for the human to decide now: ask them, and quote their answer");
  return kk::fail("talk", "the human did not write that in this conversation. Tell them what waits and let them decide; when they say yes, quote it as they wrote it");
}

}  // namespace kk::agents
