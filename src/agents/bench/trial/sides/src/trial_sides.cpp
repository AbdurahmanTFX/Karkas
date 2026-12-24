#include "kk/agents/trial_sides.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/agents/bench.hpp"
#include "kk/agents/trial_plan.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/init.hpp"
#include "kk/project/config.hpp"

namespace kk::agents {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr std::size_t kMostLog = std::size_t{128} << 20;  // of one session
constexpr const char* kSearch = "kk_spec_search,kk_spec_card";
constexpr const char* kSearchAndNeighbors = "kk_spec_search,kk_spec_card,kk_neighbors";
const std::set<std::string> kOrchestratorMay = {"Agent", "Task", "TodoWrite", "TaskCreate", "TaskUpdate", "TaskList", "TaskGet", "TaskOutput", "SendMessage", "ToolSearch",
                                                "mcp__karkas__kk_spec_search", "mcp__karkas__kk_spec_card", "mcp__karkas__kk_neighbors"};

std::string prompt_file(const std::string& name, const std::map<std::string, std::string>& vars) {
  std::string text(base::templates::get("prompts/" + name + ".txt").value_or(""));
  for (const auto& [key, value] : vars) text = base::replace_all(std::move(text), "{" + key + "}", value);
  return text;
}

Result<fs::path> write(const fs::path& file, const json& j) {
  if (auto r = base::write_file(file, base::dump_json(j, 2) + "\n"); !r) return std::unexpected(r.error());
  return file;
}

json karkas_server(const SideStart& s, const char* tools) {
  return {{"mcpServers", {{"karkas", {{"command", s.karkas.string()}, {"args", {"mcp", "--project", s.copy.string(), "--tools", tools}}}}}}};
}

// What Claude Code is started with, whatever the side.
std::vector<std::string> argv_of(const TrialPlan& plan, const TrialSide& side, const SideStart& s, const std::string& prompt, const project::Config& cfg) {
  BenchOptions o;
  o.method = side.name == "B" ? "B" : "A";
  o.model = side.model.empty() ? plan.model : side.model;
  o.auth = plan.auth;
  o.karkas = s.karkas;
  auto c = cfg;
  c.bench_max_budget_usd = plan.run_usd;
  return bench_claude_argv(o, c, s.copy, prompt);
}

json list(const char* tools) {
  json out = json::array();
  for (const auto& t : base::split(tools, ',')) out.push_back("mcp__karkas__" + t);
  return out;
}

// A path as a tool was given it, from the root of the copy; "" outside of it.
std::string inside(const fs::path& copy, const std::string& path) {
  if (path.empty()) return {};
  const fs::path p(path);
  const auto rel = (p.is_absolute() ? p : copy / p).lexically_normal().lexically_relative(copy.lexically_normal()).generic_string();
  return rel.starts_with("..") ? std::string() : rel;
}

// The files a call looks at or changes; of a command, the words that are files of a block.
std::vector<std::string> files_of(const fs::path& copy, const std::string& tool, const json& input) {
  std::vector<std::string> out;
  for (const char* key : {"file_path", "path", "notebook_path"}) {
    if (auto f = inside(copy, base::json_text(input, key)); !f.empty()) out.push_back(std::move(f));
  }
  if (tool != "Bash") return out;
  auto command = base::json_text(input, "command");
  for (auto& c : command) {
    if (std::string_view("'\"();|&<>=`$").find(c) != std::string_view::npos) c = ' ';
  }
  for (const auto& word : base::split_ws(command)) {
    if (auto f = inside(copy, word); !f.empty()) out.push_back(std::move(f));
  }
  return out;
}

// What starts something else: words of the shell and programs with another one behind them.
const std::set<std::string> kStarters = {"!",    "if",   "then", "elif",  "else", "do",   "while", "until", "env",  "sudo",   "time",    "timeout", "nice", "nohup",
                                         "exec", "xargs", "sh",  "bash",  "zsh",  "npx",  "bunx",  "uvx",   "uv",   "run",    "node",    "python",  "python3", "docker"};

// "/usr/bin/graph" and "@scope/graph@1.2": graph.
std::string program_name(std::string_view word) {
  word.remove_prefix(word.find_last_of("/\\") + 1);
  word = word.substr(0, word.find('@'));
  if (word.ends_with(".exe")) word.remove_suffix(4);
  return std::string(word);
}

// The programs a line of the shell starts. The shell is not read: quotes are dropped, what stands between ; | & ( ) is a command.
std::set<std::string> programs_of(std::string line, const fs::path& copy = {}) {
  std::set<std::string> out;
  line = base::replace_all(std::move(line), "$(", "\n");
  for (auto& c : line) {
    if (std::string_view(";|&(){}`").find(c) != std::string_view::npos) c = '\n';
    else if (c == '"' || c == '\'') c = ' ';
  }
  for (const auto& piece : base::split(line, '\n')) {
    for (const auto& word : base::split_ws(piece)) {
      if (word.starts_with('-') || base::contains(word, "=") || (word[0] >= '0' && word[0] <= '9')) continue;  // an option, a variable, a time
      const auto name = program_name(word);
      if (kStarters.contains(name)) continue;
      const bool of_copy = !copy.empty() && !word.starts_with('@') && base::contains(word, "/") && !inside(copy, word).empty();
      if (!name.empty() && !of_copy) out.insert(name);
      break;
    }
  }
  return out;
}

// "Block: lib.fse, lib.read" of a ticket.
std::set<std::string> blocks_of(const std::string& ticket) {
  for (const auto& line : base::split(ticket, '\n')) {
    for (const char* head : {"Block:", "Blocks:"}) {
      if (!line.starts_with(head)) continue;
      const auto names = base::split(base::replace_all(line.substr(std::string_view(head).size()), "`", ""), ',');
      return {names.begin(), names.end()};
    }
  }
  return {};
}

std::string text_of(const json& content) {
  if (content.is_string()) return content.get<std::string>();
  std::string out;
  if (content.is_array()) {
    for (const auto& c : content) out += base::json_text(c, "text");
  }
  return out;
}

}  // namespace

Result<std::vector<std::string>> start_side(const TrialPlan& plan, const TrialSide& side, const TrialTask& task, const SideStart& s, const project::Config& cfg) {
  std::string prompt = (s.marker.empty() ? "" : "[" + s.marker + "] ") + task.text + "\n\nThis directory is the repository. Make the change; nobody answers questions. The build and the tests: " + plan.check;
  const std::string claims = s.formula.empty() ? std::string() : "\n\nThe task said in the words of the project: " + s.formula;
  if (side.name == "A") return argv_of(plan, side, s, prompt, cfg);
  if (side.name == "B") {
    if (auto r = edit::write_agent_guide(s.copy, "CLAUDE.md"); !r) return std::unexpected(r.error());
    if (auto r = bench_karkas_files(s.copy, s.karkas); !r) return std::unexpected(r.error());
    return argv_of(plan, side, s, prompt, cfg);
  }
  fs::path servers;
  if (side.name == "G") {
    const auto text = base::read_file(side.mcp);
    if (!text) return std::unexpected(text.error());
    auto quoted = base::dump_json(s.copy.string());  // inside of a string of JSON: a path of Windows has backslashes
    auto j = json::parse(base::replace_all(*text, "{dir}", quoted.substr(1, quoted.size() - 2)), nullptr, false);
    if (!j.is_object() || !j.contains("mcpServers")) return fail("trial", side.mcp + " has no \"mcpServers\"");
    auto f = write(s.aside / "mcp.json", j);
    if (!f) return std::unexpected(f.error());
    servers = *f;
  } else {
    auto f = write(s.aside / "mcp.json", karkas_server(s, side.name == "K" ? kSearchAndNeighbors : kSearch));
    if (!f) return std::unexpected(f.error());
    servers = *f;
  }
  if (side.name == "K1") prompt += "\n\nBefore searching the code, call kk_spec_search with the task; it returns candidate blocks with their guarantees." + claims;
  if (side.name == "K") prompt += claims;
  auto argv = argv_of(plan, side, s, prompt, cfg);
  std::vector<std::string> more = {"--mcp-config", servers.string()};
  if (side.name == "K") {
    json may = list(kSearchAndNeighbors);
    may.push_back("Agent(worker)");
    const auto worker = side.worker.empty() ? (side.model.empty() ? plan.model : side.model) : side.worker;
    const json agents = {{"orchestrator", {{"description", "decides which blocks change"}, {"prompt", prompt_file("trial_orchestrator", {})}, {"tools", may}}},
                         {"worker",
                          {{"description", "changes one block by its ticket"},
                           {"prompt", prompt_file("trial_worker", {{"karkas", s.karkas.string()}, {"check", plan.check}})},
                           {"tools", {"Read", "Edit", "Write", "Bash", "Grep", "Glob"}},
                           {"model", worker}}}};
    const auto f = write(s.aside / "agents.json", agents);
    if (!f) return std::unexpected(f.error());
    for (auto a : {std::string("--agents"), f->string(), std::string("--agent"), std::string("orchestrator")}) more.push_back(std::move(a));
  }
  argv.insert(argv.end(), more.begin(), more.end());
  return argv;
}

std::vector<std::string> ask_argv(const TrialPlan& plan, const std::string& model, const std::string& prompt, const project::Config& cfg) {
  auto argv = argv_of(plan, {.name = "A", .model = model}, {}, prompt, cfg);
  argv.insert(argv.end(), {"--tools", ""});
  return argv;
}

base::RunOptions start_options(const TrialPlan& plan, std::vector<std::string> argv, const fs::path& dir) {
  base::RunOptions o;
  o.argv = std::move(argv);
  o.cwd = dir;
  o.timeout = std::chrono::minutes(plan.run_minutes);
  o.max_output = kMostLog;
  o.clean_env = false;  // Claude Code needs its login
  o.unset_env = {"CLAUDECODE", "CLAUDE_CODE_ENTRYPOINT"};
  if (plan.auth == "subscription") o.unset_env.insert(o.unset_env.end(), {"ANTHROPIC_API_KEY", "ANTHROPIC_AUTH_TOKEN"});
  return o;
}

std::set<std::string> foreign_programs(const TrialPlan& plan, const TrialSide& side) {
  std::set<std::string> out;
  if (!side.has_cards()) out.insert("karkas");
  const auto* g = plan.side("G");
  if (g == nullptr || side.name == "G") return out;
  const auto servers = json::parse(base::read_file(g->mcp).value_or(""), nullptr, false);
  if (!servers.is_object() || !servers.contains("mcpServers") || !servers["mcpServers"].is_object()) return out;
  for (const auto& s : servers["mcpServers"]) {
    auto line = base::json_text(s, "command");
    if (const auto args = s.is_object() ? s.find("args") : s.end(); args != s.end() && args->is_array()) {
      for (const auto& a : *args) line += " " + (a.is_string() ? a.get<std::string>() : std::string());
    }
    auto names = programs_of(line);
    std::erase_if(names, [](const std::string& n) { return base::contains(n, "."); });  // index.js says nothing of whose it is
    out.merge(names);
  }
  return out;
}

Result<TrialAnswer> ask_alone(const TrialPlan& plan, const std::string& prompt, const fs::path& empty, const project::Config& cfg) {
  const auto r = base::run(start_options(plan, ask_argv(plan, plan.model, prompt, cfg), empty));
  if (!r) return std::unexpected(r.error());
  const auto c = conduct_of(r->output, {.name = "A"}, empty, [](const std::string&) { return std::string(); });
  if (!c.error.empty()) return fail("trial", "the service: " + c.error);
  if (!c.finished) return fail("trial", "the service: the session ended without a result: " + base::truncate_utf8(base::trim(r->output), 300));
  BenchResult b;
  parse_claude_json(r->output, b);
  return TrialAnswer{c.answer, b.cost_usd};
}

Conduct conduct_of(std::string_view log, const TrialSide& side, const fs::path& copy, const std::function<std::string(const std::string&)>& block_of) {
  Conduct out;
  std::map<std::string, std::set<std::string>> ticket;  // the call that sent a worker -> the blocks it may work on
  std::set<std::string> searches, outside;
  bool working = false;  // the first worker was sent, the first file opened
  while (!log.empty()) {
    const auto end = log.find('\n');
    const auto line = log.substr(0, end);
    log.remove_prefix(end == std::string_view::npos ? log.size() : end + 1);
    if (!line.starts_with('{')) continue;
    const auto j = json::parse(line, nullptr, false);
    if (!j.is_object()) continue;
    const auto type = base::json_text(j, "type");
    if (type == "system" && j.contains("mcp_servers")) {
      for (const auto& m : j["mcp_servers"]) {
        if (base::json_text(m, "status") == "failed") out.error = "the server " + base::json_text(m, "name") + " did not start";
      }
      continue;
    }
    if (type == "result") {
      out.finished = true;
      out.answer = base::json_text(j, "result");
      const auto how = base::json_text(j, "subtype");
      const auto it = j.find("is_error");
      // A run that spent its own budget or its steps has failed; one the service cut off says nothing.
      if (it != j.end() && it->is_boolean() && it->get<bool>() && !how.starts_with("error_max")) out.error = base::truncate_utf8(how + ": " + base::json_text(j, "result"), 300);
      continue;
    }
    const auto message = j.find("message");
    if (message == j.end() || !message->is_object() || !message->contains("content") || !(*message)["content"].is_array()) continue;
    const auto parent = base::json_text(j, "parent_tool_use_id");
    for (const auto& c : (*message)["content"]) {
      const auto what = base::json_text(c, "type");
      if (what == "tool_result" && !working && searches.contains(base::json_text(c, "tool_use_id"))) {
        out.seen += static_cast<int>(base::estimate_tokens(text_of(c.value("content", json()))));
      }
      if (what != "tool_use") continue;
      const auto name = base::json_text(c, "name");
      const auto input = c.value("input", json::object());
      ++out.tools[name];
      if (name == "Bash") out.programs.merge(programs_of(base::json_text(input, "command"), copy));
      const auto files = files_of(copy, name, input);
      if (name.starts_with("mcp__karkas__")) searches.insert(base::json_text(c, "id"));
      if (name == "Agent" || name == "Task") {
        ++out.dispatched;
        working = true;
        ticket[base::json_text(c, "id")] = blocks_of(base::json_text(input, "prompt"));
      }
      if (parent.empty()) {
        working = working || !files.empty();
        if (side.name == "K" && !kOrchestratorMay.contains(name)) {
          const auto command = base::truncate_utf8(base::json_text(input, "command"), 80);
          out.forbidden.push_back(name + (command.empty() && files.empty() ? "" : " " + (command.empty() ? files.front() : command)));
        }
        continue;
      }
      if (side.name != "K") continue;
      const auto may = ticket.find(parent);
      for (const auto& f : files) {
        const auto block = block_of(f);
        if (!block.empty() && (may == ticket.end() || !may->second.contains(block))) outside.insert(f);
      }
    }
  }
  out.outside.assign(outside.begin(), outside.end());
  return out;
}

}  // namespace kk::agents
