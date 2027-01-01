#include "kk/models/mcp_turns.hpp"

#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/launcher.hpp"
#include "kk/models/mcp_queue.hpp"
#include "kk/project/model.hpp"
#include "kk/project/tickets.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <iterator>
#include <cstdio>
#include <map>
#include <optional>
#include <nlohmann/json.hpp>
#include <set>
#include <thread>

namespace kk::models {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

// "name(path: string*, limit: integer)" from a JSON schema of the input (* = required).
std::string signature(const json& tool) {
  std::string out = base::json_str(tool, "name") + "(";
  const json& schema = tool.contains("input_schema") ? tool["input_schema"] : json::object();
  std::set<std::string> required;
  if (schema.contains("required") && schema["required"].is_array()) {
    for (const auto& r : schema["required"]) {
      if (r.is_string()) required.insert(r.get<std::string>());
    }
  }
  bool first = true;
  if (schema.contains("properties") && schema["properties"].is_object()) {
    for (const auto& [name, p] : schema["properties"].items()) {
      if (!first) out += ", ";
      first = false;
      std::string type = base::json_str(p, "type");
      if (type == "array" && p.contains("items")) type = "array of " + base::json_str(p["items"], "type");
      if (p.contains("enum") && p["enum"].is_array()) {
        std::vector<std::string> vals;
        for (const auto& v : p["enum"]) vals.push_back(v.is_string() ? v.get<std::string>() : v.dump());
        type = base::join(vals, "|");
      }
      out += name + (required.contains(name) ? "*" : "") + ": " + (type.empty() ? "any" : type);
    }
  }
  return out + ")";
}

std::string who(const McpTurn& t) {
  std::string role = t.role.empty() ? "agent" : t.role;
  std::string at = t.block.empty() || t.block == "root" ? "the project" : t.block;
  std::string s = fmt::format("{} at {}", role, at);
  if (!t.ticket.empty()) s = t.ticket + " · " + s;
  return s;
}

// Who serves the turn: the Claude Code subagent of its tier, the MCP client its tier is bound to (ADR 0056), or any.
std::string served_by(const McpTurn& t) {
  if (!t.subagent.empty()) return "Claude Code subagent " + t.subagent;
  if (!t.client.empty()) return "MCP client " + mcp_client_name(t.client);
  return "any MCP client";
}

std::string model_line(const McpTurn& t) {
  std::string tier = t.tier.empty() ? "?" : t.tier;
  if (t.model.empty() || t.model == tier) return fmt::format("model: tier {} ({})", tier, served_by(t));
  return fmt::format("model: tier {} → {} ({})", tier, t.model, served_by(t));
}

// Claude Code and OpenCode show a tool result of 50,000 characters at most: the first puts a longer one into a file the
// agent may not read and shows its first 2 KB (docs/adr/0085). The middle goes, where the files of the context are; the
// rules and tools before it and the task after it stay.
std::string fit_client(std::string text) {
  constexpr std::size_t kMax = 49000;
  if (text.size() <= kMax) return text;
  std::string head = base::truncate_utf8(text, kMax * 3 / 5);
  if (auto nl = head.rfind('\n'); nl != std::string::npos && nl > kMax / 2) head.resize(nl + 1);
  auto from = text.size() - kMax * 3 / 10;
  if (auto nl = text.find('\n', from); nl != std::string::npos && nl + 1 < text.size() && nl < from + 4000) from = nl + 1;
  while (from < text.size() && (static_cast<unsigned char>(text[from]) & 0xC0) == 0x80) ++from;
  return head + fmt::format("\n[... {} characters are left out here, a client shows no more; read what you need of it with your tools ...]\n\n",
                            from - head.size()) +
         text.substr(from);
}

// The text of one message block for the model.
std::string block_text(const json& b, const std::map<std::string, std::string>& tool_names) {
  auto type = base::json_str(b, "type");
  if (type == "text") return base::json_str(b, "text");
  if (type == "tool_use") {
    return fmt::format("(call {} {})", base::json_str(b, "name"), b.contains("input") ? base::dump_json(b["input"]) : "{}");
  }
  if (type == "tool_result") {
    auto it = tool_names.find(base::json_str(b, "tool_use_id"));
    std::string name = it == tool_names.end() ? "tool" : it->second;
    bool err = b.value("is_error", false);
    std::string out = fmt::format("--- result of {}{} ---\n{}", name, err ? " (error)" : "", base::json_str(b, "content"));
    // Its pictures by their files: the MCP server sends them to the client as images (docs/adr/0093).
    if (b.contains("images") && b["images"].is_array()) {
      for (const auto& im : b["images"]) {
        if (auto p = base::json_str(im, "path"); !p.empty()) out += (out.ends_with('\n') ? "" : "\n") + std::string(base::kImageLine) + p + "\n";
      }
    }
    return out;
  }
  return {};
}

// The assistant of the chat: the work it hands out has tickets of its own, its run has none (docs/adr/0098).
bool hands_out(const McpTurn& own) { return own.ticket.empty() && own.role == "assistant"; }

// The roles whose agent writes the code of a ticket.
bool writes_code(std::string_view role) { return role == "worker" || role == "composer" || role == "builder" || role == "repair"; }

// A run of the same ticket that waits while `run` has no turn waiting: an agent of `run` asked
// another agent (the `ask` tool) and its run waits on that one. Served by the same client, or
// both would wait for ever. The assistant waits for whoever works.
const McpTurn* nested_turn(const std::vector<McpTurn>& waiting, const McpTurn& own) {
  const bool any = hands_out(own);
  if (own.ticket.empty() && !any) return nullptr;
  for (const auto& w : waiting) {
    if (w.run == own.run) return nullptr;  // the own run goes on
  }
  for (const auto& w : waiting) {
    if ((any || w.ticket == own.ticket) && w.run != own.run && !w.taken) return &w;
  }
  return nullptr;
}

std::string nested_note(const McpTurn& nested, const McpTurn& own, const std::string& own_turn) {
  return fmt::format("Your run {} waits for this one: a run of {} ({}). Serve it to its end with kk_agent_act; then "
                     "call kk_agent_next(run=\"{}\"{}) to go on with yours.\n\n",
                     own.run, hands_out(own) ? "the work it started" : "the same ticket", who(nested), own.run,
                     own_turn.empty() ? "" : fmt::format(", after=\"{}\"", own_turn));
}

// The first line of a run's journal: its ticket, role, block, tier.
json run_start(const fs::path& root, const std::string& run) {
  const auto text = base::read_file(root / ".karkas" / "runs" / run);
  return text ? json::parse(text->substr(0, text->find('\n')), nullptr, false) : json();
}

// The turn the client answered last comes right before `t` in the same run: the client has seen
// everything up to its answer, so the turn shows only what is new (free of the system prompt,
// tools and every earlier message — the bulk of a whole turn).
bool follows(const McpTurn& t, const std::string& after) {
  if (after.empty() || t.seq <= 1) return false;
  auto dash = after.rfind('-');
  if (dash == std::string::npos) return false;
  auto stem = t.run.ends_with(".jsonl") ? t.run.substr(0, t.run.size() - 6) : t.run;
  if (after.substr(0, dash) != stem) return false;
  int seq = 0;
  for (char c : after.substr(dash + 1)) {
    if (c < '0' || c > '9') return false;
    seq = seq * 10 + (c - '0');
  }
  return seq + 1 == t.seq;
}

// Sections of the first message (the agent's context and task): a line "--- x", "=== x" or "@x"
// starts one. Header → text.
std::vector<std::pair<std::string, std::string>> sections(const std::string& text) {
  std::vector<std::pair<std::string, std::string>> out = {{"(start)", ""}};
  std::size_t start = 0;
  while (start < text.size()) {
    auto end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    auto line = text.substr(start, end - start);
    if (line.starts_with("--- ") || line.starts_with("=== ") || line.starts_with("@")) out.emplace_back(line, "");
    out.back().second += line + "\n";
    start = end + 1;
  }
  return out;
}

std::string first_message_text(const json& req) {
  const json& messages = req.contains("messages") && req["messages"].is_array() ? req["messages"] : json::array();
  if (messages.empty()) return {};
  std::string out;
  for (const auto& b : messages[0].value("content", json::array())) {
    if (base::json_str(b, "type") == "text") out += base::json_str(b, "text") + "\n";
  }
  return out;
}

std::string hex(std::uint64_t v) { return fmt::format("{:016x}", v); }

std::string to_human(const McpTurn& t) { return fmt::format("kk_agent_act(turn=\"{}\", calls=[], text=\"<your words to the human>\")", t.id); }

// How a client answers: as an agent with its tools until one of them ends the run, as the assistant in words for the human.
std::string rules(const McpTurn& t, bool converses) {
  if (converses) {
    return fmt::format(
        "\nYou are the model of this Karkas agent, who talks with the human in the chat. Answer the human with {}: that ends the run. "
        "To look or to do something first: kk_agent_act(turn=\"{}\", calls=[{{\"name\": \"<tool>\", \"input\": {{...}}}}, ...], "
        "text=\"<words the human sees at once, or nothing>\"), calling only the agent's tools below: Karkas runs them and shows the "
        "results in the next turn. A tool that starts work comes back when the work is done, which can take long: ask again with "
        "kk_agent_next as you are told.\n",
        to_human(t), t.id);
  }
  return fmt::format(
      "\nYou are the model of this Karkas agent. Answer only with kk_agent_act(turn=\"{}\", calls=[{{\"name\": \"<tool>\", "
      "\"input\": {{...}}}}, ...], text=\"<optional thoughts>\"), calling only the agent's tools below: Karkas runs them in its "
      "sandbox and shows the results in the next turn. The run ends with the tool its instructions name as the end.\n",
      t.id);
}

std::string tools_text(const json& req) {
  std::string out;
  for (const auto& tool : req.value("tools", json::array())) out += signature(tool) + "\n" + base::json_str(tool, "description") + "\n";
  return out;
}

// What went to the client and back, per turn (.karkas/mcp/traffic/<run>.jsonl): the engine turns it
// into an estimate of the client's tokens for the journal and the ticket's cost (ADR 0026).
void record_traffic(const fs::path& root, const McpTurn& t, const json& line) {
  std::error_code ec;
  auto dir = root / ".karkas" / "mcp" / "traffic";
  fs::create_directories(dir, ec);
  auto stem = t.run.ends_with(".jsonl") ? t.run.substr(0, t.run.size() - 6) : t.run;
  (void)base::append_file(dir / (stem + ".jsonl"), base::dump_json(line) + "\n");
}

// What a client was shown of a run (.karkas/mcp/shown/<run>.json): the role, block and the hashes of
// its system prompt, tools and first-message sections, so a later run of the same role can leave out
// what that client has already (ADR 0026).
json shown_record(const McpTurn& t, const json& req) {
  json sec = json::object();
  for (const auto& [h, text] : sections(first_message_text(req))) sec[h] = hex(base::fnv1a64(text));
  return {{"run", t.run},
          {"role", t.role},
          {"block", t.block},
          {"system", hex(base::fnv1a64(base::json_str(req, "system")))},
          {"tools", hex(base::fnv1a64(tools_text(req)))},
          {"sections", sec}};
}

// "run X — tester at desktop, tier cheap → subagent karkas-cheap" (or without subagent for non-Claude clients).
std::string run_line(const McpTurn& t) {
  if (!t.subagent.empty()) {
    return fmt::format("run {} — {}, tier {} → subagent {}", t.run, who(t), t.tier.empty() ? "?" : t.tier, t.subagent);
  }
  if (!t.client.empty()) {
    return fmt::format("run {} — {}, tier {} → for {}", t.run, who(t), t.tier.empty() ? "?" : t.tier, mcp_client_name(t.client));
  }
  return fmt::format("run {} — {}, tier {}", t.run, who(t), t.tier.empty() ? "?" : t.tier);
}

// A ticket whose engine has stopped: closed or escalated ("" while it goes on).
std::string ticket_end(const fs::path& root, const std::string& id) {
  if (id.empty()) return {};
  auto t = project::TicketStore(root).load(id);
  if (!t) return {};
  if (t->status.value == "closed" || t->status.value == "escalated") return t->status.value;
  return {};
}

}  // namespace

std::string ended_ticket_text(const fs::path& root, const std::string& id, int exit_code, const std::string& log, bool& reported) {
  project::TicketStore store(root);
  auto t = store.load(id);
  if (!t) return fmt::format("{}: ended (exit code {}); its log is {}.\n", id, exit_code, log);
  std::string status = t->result_value("status");
  std::string head = fmt::format("{}: ended — {}{}", id, t->status.value, status.empty() ? "" : " (status " + status + ")");
  if (reported) return fmt::format("{}; its result was shown when it ended (kk_ticket_view(id=\"{}\") shows it again).\n", head, id);
  reported = true;
  auto cut = [](std::string text) {
    constexpr std::size_t kMax = 240;
    if (text.size() > kMax) text = text.substr(0, kMax - 3) + "...";
    return text;
  };
  std::string out = head + ".\n";
  int facts = 0;
  for (const auto& e : t->trail) {
    if (e.type != project::TrailEntry::Type::Fact || ++facts > 8) continue;
    out += "  fact   " + cut(e.text) + "\n";
  }
  for (const auto& r : t->result) {
    if (r.key == "verify" || r.key == "api" || r.key == "note" || r.key == "fix" || r.key == "files") {
      out += fmt::format("  {:<6} {}\n", r.key, cut(r.text));
    }
  }
  out += fmt::format("  (kk_ticket_view(id=\"{}\") shows the whole ticket.)\n", id);
  if (t->status.value == "closed") {
    out += "  With the result tell the user that this chat may be cleared (/clear in Claude Code): kk_now gives a new one the state.\n";
  }
  return out;
}

std::string format_turn(const McpTurn& t, const std::string& request_json, bool whole) {
  return format_turn(t, request_json, whole, std::string());
}

std::string format_turn(const McpTurn& t, const std::string& request_json, bool whole, const std::string& seen_run_json) {
  auto seen_json = seen_run_json.empty() ? json() : json::parse(seen_run_json, nullptr, false);
  const json* seen_run = seen_json.is_object() ? &seen_json : nullptr;
  auto req = json::parse(request_json, nullptr, false);
  if (!req.is_object()) return "turn " + t.id + ": the request cannot be read";
  std::string out = fmt::format("TURN {} · {} · turn {} of this run\n{}\n", t.id, who(t), t.seq, model_line(t));
  const json& messages = req.contains("messages") && req["messages"].is_array() ? req["messages"] : json::array();
  // Tool names by call id (results name the tool they answer).
  std::map<std::string, std::string> tool_names;
  for (const auto& m : messages) {
    for (const auto& b : m.value("content", json::array())) {
      if (base::json_str(b, "type") == "tool_use") tool_names[base::json_str(b, "id")] = base::json_str(b, "name");
    }
  }
  std::size_t from = 0;
  // A conversation: the human reads an answer without calls, and it ends the run (docs/adr/0098).
  const bool converses = req.value("converses", false);
  // A run of the same role the client served already (seen): what it has is not sent again.
  bool same_prefix = seen_run != nullptr && seen_run->is_object() &&
                     seen_run->value("system", "") == hex(base::fnv1a64(base::json_str(req, "system"))) &&
                     seen_run->value("tools", "") == hex(base::fnv1a64(tools_text(req)));
  std::string ref = same_prefix ? seen_run->value("run", "") : std::string();
  if (whole && same_prefix) {
    out += fmt::format("\nYou are the model of this agent, as in run {}: the same system prompt and tools (not repeated). Answer "
                       "with {} using only its tools.\n",
                       ref, converses ? to_human(t) + ", or first calls=[...]" : fmt::format("kk_agent_act(turn=\"{}\", calls=[...])", t.id));
    out += "\n=== MESSAGES (sections unchanged since that run are left out) ===\n";
  } else if (whole) {
    out += rules(t, converses);
    out += "\n=== SYSTEM ===\n" + base::json_str(req, "system") + "\n";
    out += "\n=== TOOLS (input fields, * = required) ===\n";
    for (const auto& tool : req.value("tools", json::array())) {
      out += "• " + signature(tool) + "\n  " + base::replace_all(base::json_str(tool, "description"), "\n", "\n  ") + "\n";
    }
    out += "\n=== MESSAGES ===\n";
  } else {
    // Only what came after the model's own last answer.
    for (std::size_t i = 0; i < messages.size(); ++i) {
      if (base::json_str(messages[i], "role") == "assistant") from = i + 1;
    }
    out += "\n=== NEW SINCE YOUR LAST ANSWER ===\n";
  }
  for (std::size_t i = from; i < messages.size(); ++i) {
    const auto& m = messages[i];
    std::string role = base::json_str(m, "role");
    if (whole) out += "\n[" + (role == "assistant" ? std::string("your earlier answer") : role) + "]\n";
    if (whole && same_prefix && i == 0) {
      // The first message: its sections that did not change since the seen run collapse to one line.
      const json& prev = seen_run->contains("sections") ? (*seen_run)["sections"] : json::object();
      for (const auto& [h, text] : sections(first_message_text(req))) {
        if (prev.contains(h) && prev[h].is_string() && prev[h].get<std::string>() == hex(base::fnv1a64(text))) {
          if (h != "(start)") out += h + "  (unchanged since run " + ref + ")\n";
          continue;
        }
        out += text;
      }
      continue;
    }
    for (const auto& b : m.value("content", json::array())) {
      auto text = block_text(b, tool_names);
      if (!text.empty()) out += text + "\n";
    }
  }
  out += converses ? fmt::format("\nAnswer the human with {}, or call tools with calls=[...].\n", to_human(t))
                   : fmt::format("\nAnswer with kk_agent_act(turn=\"{}\", calls=[...], text=\"...\").\n", t.id);
  return out;
}

McpTurns::McpTurns(fs::path project_root) : root_(std::move(project_root)), queue_(root_ / ".karkas" / "mcp") {}

void McpTurns::set_client(std::string id) {
  std::lock_guard lk(client_mu_);
  client_ = std::move(id);
}

std::string McpTurns::client() const {
  std::lock_guard lk(client_mu_);
  return client_;
}

bool McpTurns::mine(const McpTurn& t) const {
  if (t.client.empty()) return true;
  std::lock_guard lk(client_mu_);
  return client_.empty() || client_ == t.client;
}

std::string McpTurns::ticket_of_run(const std::string& run) const { return base::json_str(run_start(root_, run), "ticket"); }

std::string McpTurns::run_end(const std::string& run) const {
  if (run.empty()) return {};
  auto text = base::read_file(root_ / ".karkas" / "runs" / run);
  if (!text) return {};
  std::string outcome;
  std::string terminal;
  for (const auto& line : base::split(*text, '\n', false)) {
    if (line.find("\"run_end\"") == std::string::npos && line.find("\"kind\":\"end\"") == std::string::npos) continue;
    auto j = json::parse(line, nullptr, false);
    if (!j.is_object()) continue;
    if (base::json_str(j, "type") == "run_end") {
      if (outcome.empty()) outcome = base::json_str(j, "outcome");
      return fmt::format("{}{}", outcome.empty() ? "ended" : outcome, terminal.empty() ? "" : " (" + terminal + ")");
    }
    if (j.contains("data")) {
      outcome = base::json_str(j["data"], "outcome");
      terminal = base::json_str(j["data"], "terminal");
    }
  }
  // A program that was killed wrote no end, and a session it started would ask for ever (docs/adr/0098). Only for these: who serves by hand
  // may sit in a sandbox that does not see the program.
  const auto start = run_start(root_, run);
  const int pid = start.is_object() ? start.value("pid", 0) : 0;
  return pid > 0 && !base::pid_alive(pid) && fs::exists(RunLauncher::marker(root_, run)) ? "its program was stopped" : "";
}

// The newest run among `seen` with the same role (and preferably block) as `t`, from what was shown.
std::optional<std::string> McpTurns::seen_like(const McpTurn& t, const std::vector<std::string>& seen) const {
  std::optional<json> best;
  for (const auto& r : seen) {
    if (r == t.run) continue;
    auto text = base::read_file(root_ / ".karkas" / "mcp" / "shown" / (r + ".json"));
    if (!text) continue;
    auto j = json::parse(*text, nullptr, false);
    if (!j.is_object() || j.value("role", "") != t.role) continue;
    bool same_block = j.value("block", "") == t.block;
    if (!best || same_block || j.value("run", "") > best->value("run", "")) {
      if (best && best->value("block", "") == t.block && !same_block) continue;
      best = j;
    }
  }
  if (!best) return std::nullopt;
  return best->dump();
}

std::string McpTurns::show(const McpTurn& t, const std::string& req_text, bool whole, const std::vector<std::string>& seen) {
  auto req = json::parse(req_text, nullptr, false);
  if (whole && req.is_object()) {
    std::error_code ec;
    fs::create_directories(root_ / ".karkas" / "mcp" / "shown", ec);
    (void)base::write_file(root_ / ".karkas" / "mcp" / "shown" / (t.run + ".json"), base::dump_json(shown_record(t, req)) + "\n");
  }
  auto ref = whole ? seen_like(t, seen) : std::nullopt;
  auto text = fit_client(format_turn(t, req_text, whole, ref ? *ref : std::string()));
  record_traffic(root_, t, {{"turn", t.id}, {"shown", text.size()}, {"whole", whole}, {"seen", ref.has_value()}});
  return text;
}

std::string McpTurns::show_nested(const McpTurn& nested, const McpTurn& own, const std::string& own_turn, const std::vector<std::string>& seen) {
  queue_.take(nested.id);
  const auto req = queue_.request(nested.id);
  if (!req) return {};
  if (hands_out(own)) {
    const std::lock_guard lock(client_mu_);
    own_run_ = own.run;
    own_turn_ = own_turn;
  }
  return nested_note(nested, own, own_turn) + show(nested, *req, true, seen);
}

std::string McpTurns::back_to_own() const {
  const std::lock_guard lock(client_mu_);
  if (own_run_.empty() || !run_end(own_run_).empty()) return {};
  return fmt::format("Go on with your run {0}: kk_agent_next(run=\"{0}\"{1}).", own_run_, own_turn_.empty() ? "" : fmt::format(", after=\"{}\"", own_turn_));
}

std::string McpTurns::first_run(const std::string& ticket, int wait_s) const {
  auto t0 = std::chrono::steady_clock::now();
  while (true) {
    for (const auto& t : queue_.waiting()) {
      if (t.ticket != ticket || t.taken || fs::exists(RunLauncher::marker(root_, t.run))) continue;
      if (!mine(t)) return run_line(t) + " (not yours: leave it to that client)";
      return run_line(t);
    }
    if (stopped() || !ticket_end(root_, ticket).empty() || std::chrono::steady_clock::now() - t0 >= std::chrono::seconds(wait_s)) return {};
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

std::string McpTurns::after_run(const std::string& ticket, const std::string& run, int wait_s) const {
  auto t0 = std::chrono::steady_clock::now();
  if (ticket.empty() || !project::TicketStore(root_).load(ticket)) wait_s = 0;  // no ticket to wait for
  // A session Karkas started serves this run alone: it ends now, for the ticket waits for its cost (bugs.txt 31).
  if (fs::exists(RunLauncher::marker(root_, run))) wait_s = 0;
  while (!ticket.empty()) {
    for (const auto& t : queue_.waiting()) {
      if (t.ticket != ticket || t.run == run || t.taken || fs::exists(RunLauncher::marker(root_, t.run))) continue;
      if (!mine(t)) {
        return fmt::format("Next of {}: {}. It is for {}: leave it to that client; stop and name it in one line.", ticket,
                           run_line(t), mcp_client_name(t.client));
      }
      if (t.subagent.empty()) {
        return fmt::format("Next of {}: {}. Serve it with kk_agent_next(run=\"{}\", seen=[the runs you served]).",
                           ticket, run_line(t), t.run);
      }
      // Who tests what a run wrote does it with eyes of its own (docs/adr/0100): not in the session that wrote it.
      if (t.role == "tester" && writes_code(base::json_str(run_start(root_, run), "role"))) {
        return fmt::format("Next of {}: {}. It tests what you wrote, so it goes to a new subagent of that name and not to you, also if you are {}: stop and "
                           "name it in one line.",
                           ticket, run_line(t), t.subagent);
      }
      return fmt::format("Next of {}: {}. Serve it only if you are {}: kk_agent_next(run=\"{}\", seen=[the runs you served]). "
                         "Otherwise stop and name it in one line.",
                         ticket, run_line(t), t.subagent, t.run);
    }
    if (auto end = ticket_end(root_, ticket); !end.empty()) {
      const auto own = back_to_own();
      return fmt::format("{} has ended ({}){}", ticket, end, own.empty() ? ": nothing is left to serve. Stop and say so in one line." : ". " + own);
    }
    if (stopped() || std::chrono::steady_clock::now() - t0 >= std::chrono::seconds(wait_s)) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  const auto own = back_to_own();
  if (own.empty() && ticket.empty() && base::json_str(run_start(root_, run), "role") == "assistant") return "Nothing is left to serve. Stop.";
  return fmt::format("No next run of {} waits yet (a build or the tests run). {}", ticket.empty() ? std::string("its ticket") : ticket,
                     own.empty() ? fmt::format("Stop and say in one line that run {} ended.", run) : own);
}

std::string McpTurns::next(const std::string& run, int wait_s, bool list, const std::string& after, const std::vector<std::string>& seen) {
  auto t0 = std::chrono::steady_clock::now();
  auto now = base::unix_now();
  auto status_text = [&] {
    std::string s = tickets_status ? tickets_status() : std::string();
    return s.empty() ? std::string() : "\n" + s;
  };
  while (true) {
    auto turns = queue_.waiting();
    if (list) {
      // Nothing waits and every ticket this server started has ended: no turn can come any more.
      if (turns.empty() && tickets_running && tickets_running() == 0) {
        return "No agent turn waits, and the tickets this server started have ended (the result of one that just ended is "
               "below; report from it)." +
               status_text();
      }
      if (!turns.empty() || stopped() || std::chrono::steady_clock::now() - t0 >= std::chrono::seconds(wait_s)) {
        if (turns.empty()) return "No agent turn waits." + status_text();
        std::string out = "Turns waiting for their model:\n";
        for (const auto& t : turns) {
          bool launched = fs::exists(RunLauncher::marker(root_, t.run));
          std::string sub = t.subagent.empty() ? std::string() : fmt::format(", subagent {}", t.subagent);
          if (!t.client.empty()) sub += fmt::format(", for {}", mcp_client_name(t.client));
          std::string model = t.model.empty() || t.model == t.tier ? std::string() : " → " + t.model;
          out += fmt::format("- run {} (turn {}): {} · tier {}{}{} · waiting {} s{}\n", t.run, t.seq, who(t), t.tier, model, sub,
                             std::max<std::int64_t>(0, now - t.ts),
                             launched     ? " · served by Karkas's own session (launch), leave it"
                             : !mine(t)   ? " · not yours, leave it to that client"
                             : t.taken    ? " · taken"
                                          : "");
        }
        out += "Serve a run with kk_agent_next(run=\"<run>\") and kk_agent_act until it ends — directly in this MCP client, or "
               "through its subagent when one is named.";
        return out + status_text();
      }
    } else {
      const McpTurn* pick = nullptr;
      for (const auto& t : turns) {
        if (!run.empty() && t.run != run) continue;
        // A turn of a tier bound to another client is that client's, also when asked for by run (ADR 0056).
        if (!mine(t)) {
          if (run.empty()) continue;
          return fmt::format("Run {} is for {} (tier {}): leave it to that client. kk_agent_next(list=true) shows the runs that "
                             "wait.",
                             run, mcp_client_name(t.client), t.tier);
        }
        // A turn another client took is left to it, unless it was abandoned (2 min) or asked by run; so is
        // a run Karkas serves with its own session (ADR 0029).
        if (run.empty() && t.taken && now - t.taken_ts < 120) continue;
        if (run.empty() && fs::exists(RunLauncher::marker(root_, t.run))) continue;
        pick = &t;
        break;
      }
      if (pick != nullptr) {
        queue_.take(pick->id);
        auto req = queue_.request(pick->id);
        if (!req) return "turn " + pick->id + " is gone (its run ended)";
        return show(*pick, *req, !follows(*pick, after), seen);
      }
      // The run has ended: no turn of it will come, say so now (ADR 0029).
      // A subagent that asks for a run that ended learns what follows, not the ticket's result: that is the main
      // session's to report, and shown once only (bugs.txt 25).
      if (!run.empty()) {
        if (auto end = run_end(run); !end.empty()) {
          return fmt::format("Run {} ended: {}. ", run, end) + after_run(ticket_of_run(run), run, std::min(wait_s, 20));
        }
      }
      // A run has its journal from its start, before its first turn: without one the name is wrong, or the client
      // reached the karkas server of another project. Waiting would never end.
      if (!run.empty() && !fs::exists(root_ / ".karkas" / "runs" / run) &&
          std::none_of(turns.begin(), turns.end(), [&](const McpTurn& t) { return t.run == run; })) {
        return fmt::format("No run {} in this project ({}): the name is wrong, or this karkas server is another project's. "
                           "kk_agent_next(list=true) shows the runs that wait here.",
                           run, root_.string());
      }
      if (!run.empty()) {
        // The run (still going) waits on a nested run of its ticket: that one comes first.
        McpTurn own;
        own.run = run;
        // A run Karkas serves with its own session leaves a nested run to a session of that run's tier: the
        // asks of a cheap leaf were served at the price of the Opus orchestrator (Endless Sky C3, ADR 0029).
        if (!fs::exists(RunLauncher::marker(root_, run))) {
          const auto start = run_start(root_, run);
          own.ticket = base::json_str(start, "ticket");
          own.role = base::json_str(start, "role");
          std::vector<McpTurn> servable;
          std::copy_if(turns.begin(), turns.end(), std::back_inserter(servable), [&](const McpTurn& w) { return mine(w); });
          if (const auto* n = nested_turn(servable, own)) {
            if (auto text = show_nested(*n, own, after, seen); !text.empty()) return text;
          }
        }
      }
      if (stopped() || std::chrono::steady_clock::now() - t0 >= std::chrono::seconds(wait_s)) {
        if (!run.empty()) {
          if (auto end = run_end(run); !end.empty()) {
            return fmt::format("Run {} ended: {}. ", run, end) + after_run(ticket_of_run(run), run, 0);
          }
          return fmt::format("No turn of run {} waits yet (its agent is busy: tool calls, a build or tests). Call kk_agent_next(run=\"{}\"{}) "
                             "again.",
                             run, run, after.empty() ? "" : fmt::format(", after=\"{}\"", after));
        }
        std::set<std::string> others;
        for (const auto& t : turns) {
          if (!mine(t)) others.insert(mcp_client_name(t.client));
        }
        if (!others.empty()) {
          return fmt::format("No agent turn for you waits; others wait for {} (their tiers are bound to those clients).",
                             base::join({others.begin(), others.end()}, ", ")) +
                 status_text();
        }
        return "No agent turn waits." + status_text();
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    now = base::unix_now();
  }
}

Result<std::string> McpTurns::act(const std::string& turn, const std::string& text, const std::string& calls_json, int wait_s) {
  auto t = queue_.turn(turn);
  if (!t) return kk::fail("mcp", "no turn " + turn + " waits (answered already, or its run ended); kk_agent_next shows what waits");
  auto req = queue_.request(turn);
  if (!req) return std::unexpected(req.error());
  auto calls = json::parse(calls_json.empty() ? "[]" : calls_json, nullptr, false);
  if (calls.is_object()) calls = json::array({calls});
  if (!calls.is_array()) return kk::fail("mcp", "calls must be a JSON array of {\"name\": \"<tool>\", \"input\": {...}}");
  // Only the agent's own tools: a wrong name is sent back now, not to the engine.
  std::set<std::string> names;
  for (const auto& tool : json::parse(*req, nullptr, false).value("tools", json::array())) names.insert(base::json_str(tool, "name"));
  for (const auto& c : calls) {
    if (!c.is_object() || !names.contains(base::json_str(c, "name"))) {
      return kk::fail("mcp", fmt::format("unknown tool {} — this agent has: {}", c.is_object() ? base::json_str(c, "name") : c.dump(),
                                         base::join(std::vector<std::string>(names.begin(), names.end()), ", ")));
    }
  }
  if (calls.empty() && base::trim(text).empty()) return kk::fail("mcp", "an answer needs a call of the agent's tools (or text)");
  json answer = {{"text", text}, {"calls", calls}};
  auto answer_text = base::dump_json(answer);
  record_traffic(root_, *t, {{"turn", turn}, {"answer", answer_text.size()}});
  if (auto r = queue_.answer(turn, answer_text); !r) return std::unexpected(r.error());
  // The engine runs the calls and asks again — or the run ends.
  auto t0 = std::chrono::steady_clock::now();
  while (!stopped() && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(wait_s)) {
    auto waiting = queue_.waiting();
    for (const auto& w : waiting) {
      if (w.run != t->run || w.id == turn) continue;
      queue_.take(w.id);
      auto next_req = queue_.request(w.id);
      if (!next_req) break;
      return show(w, *next_req, false, {});  // recorded like every turn shown (traffic)
    }
    // The run ended (the engine writes that before it starts the next agent of the ticket)...
    if (auto end = run_end(t->run); !end.empty()) {
      auto left = std::chrono::seconds(wait_s) - (std::chrono::steady_clock::now() - t0);
      int wait_next = std::clamp(static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(left).count()), 0, 20);
      return fmt::format("Run {} ended: {}. ", t->run, end) + after_run(t->ticket, t->run, wait_next);
    }
    // ... or it waits on a nested run of the same ticket (an `ask`): serve that one now — unless Karkas serves
    // the runs itself, which gives the nested run a session of its own tier (ADR 0029).
    if (const auto* n = fs::exists(RunLauncher::marker(root_, t->run)) ? nullptr : nested_turn(waiting, *t)) {
      if (auto nested = show_nested(*n, *t, turn, {}); !nested.empty()) return nested;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
  }
  return fmt::format("The agent of run {} is still working on your calls (a build or tests can take a while). Call "
                     "kk_agent_next(run=\"{}\", after=\"{}\") to get its next turn (only what is new).",
                     t->run, t->run, turn);
}

}  // namespace kk::models
