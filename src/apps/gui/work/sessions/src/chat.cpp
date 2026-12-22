#include "kk/gui/chat.hpp"

#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <map>
#include <nlohmann/json.hpp>
#include <regex>
#include <set>

#include <fmt/format.h>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/health.hpp"
#include "kk/models/mcp_queue.hpp"
#include "kk/project/config.hpp"
#include "kk/project/project_files.hpp"

#ifdef _WIN32
#include "kk/base/win_process.hpp"
#else
extern char** environ;
#endif

namespace kk::gui {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

// Words of a command line: "double" and 'single' quotes keep spaces, \" inside double quotes.
std::vector<std::string> words(std::string_view s) {
  std::vector<std::string> out;
  std::string cur;
  bool have = false;
  char quote = 0;
  for (std::size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (quote != 0) {
      if (c == quote) {
        quote = 0;
      } else if (quote == '"' && c == '\\' && i + 1 < s.size() && (s[i + 1] == '"' || s[i + 1] == '\\')) {
        cur += s[++i];
      } else {
        cur += c;
      }
    } else if (c == '"' || c == '\'') {
      quote = c;
      have = true;
    } else if (c == ' ' || c == '\t' || c == '\n') {
      if (have || !cur.empty()) out.push_back(std::move(cur));
      cur.clear();
      have = false;
    } else {
      cur += c;
    }
  }
  if (have || !cur.empty()) out.push_back(std::move(cur));
  return out;
}

const char* kind_name(ChatEntry::Kind k) {
  switch (k) {
    case ChatEntry::Kind::User: return "user";
    case ChatEntry::Kind::Progress: return "progress";
    case ChatEntry::Kind::Log: return "log";
    case ChatEntry::Kind::Result: return "result";
    case ChatEntry::Kind::Error: return "error";
    case ChatEntry::Kind::Info: return "info";
  }
  return "info";
}

ChatEntry::Kind kind_from(const std::string& s) {
  for (auto k : {ChatEntry::Kind::User, ChatEntry::Kind::Progress, ChatEntry::Kind::Log, ChatEntry::Kind::Result,
                 ChatEntry::Kind::Error}) {
    if (s == kind_name(k)) return k;
  }
  return ChatEntry::Kind::Info;
}

constexpr std::size_t kMaxEntries = 2000;

}  // namespace

std::string ChatScope::str() const {
  switch (kind) {
    case Kind::Project: return "";
    case Kind::Block: return "block " + id;
    case Kind::Ticket: return "ticket " + id;
  }
  return "";
}

NamedAgent named_agent(const std::string& text) {
  static const std::map<std::string, std::string> names = {
      {"worker", "worker"},       {"tester", "tester"},          {"architect", "architect"}, {"воркер", "worker"},
      {"работник", "worker"},     {"тестер", "tester"},          {"тестировщик", "tester"},  {"архитектор", "architect"}};
  auto t = std::string(base::trim(text));
  if (t.empty() || t[0] != '/') return {};
  const auto end = std::min(t.find_first_of(" \t\n"), t.size());
  auto it = names.find(t.substr(1, end - 1));
  if (it == names.end()) return {};
  return {it->second, std::string(base::trim(std::string_view(t).substr(end)))};
}

std::vector<SlashItem> slash_items(const std::string& text, bool notes) {
  if (text.empty() || text[0] != '/' || text.find_first_of(" \t\n") != std::string::npos) return {};
  static const std::vector<SlashItem> all = {
      {"worker", "writes the code of a block", true},
      {"tester", "writes the tests of a block", true},
      {"architect", "designs the schema", true},
      {"ask", "asks the agent of a block", false},
      {"test", "builds and runs the tests", false},
      {"check", "checks the schema and the code", false},
      {"approve", "approves a change", false},
      {"ticket", "shows or runs a ticket", false},
      {"cost", "shows what the agents cost", false},
      {"now", "shows where the work stands", false},
      {"spec", "what the parts of the blocks guarantee", false},
  };
  std::vector<SlashItem> out;
  if (notes) return out;  // a notes project has one assistant
  const auto word = std::string_view(text).substr(1);
  for (const auto& i : all) {
    if (std::string_view(i.word).starts_with(word)) out.push_back(i);
  }
  return out;
}

std::vector<std::string> chat_command(ChatMode mode, const std::string& text, std::string* error, const ChatScope& scope, bool notes) {
  auto t = std::string(base::trim(text));
  auto fail = [&](const std::string& e) {
    if (error != nullptr) *error = e;
    return std::vector<std::string>{};
  };
  if (t.empty()) return fail("empty message");
  if (t[0] != '/' && notes) {
    if (scope.kind == ChatScope::Kind::Block && !scope.id.empty()) return {"notes", "--block", scope.id, t};
    return {"notes", t};
  }
  if (t[0] != '/') {
    if (mode == ChatMode::Idea) return {"design", t};
    if (scope.kind == ChatScope::Kind::Ticket && !scope.id.empty()) return {"ticket", "run", scope.id, "--note", t};
    if (scope.kind == ChatScope::Kind::Block && !scope.id.empty()) return {mode == ChatMode::Bug ? "debug" : "task", "--block", scope.id, t};
    return {mode == ChatMode::Bug ? "debug" : "task", t};
  }
  if (const auto named = named_agent(t); !named.agent.empty()) {
    // The same request, for one agent: the orchestrator picks its block (docs/adr/0072).
    if (notes) return fail("notes have one assistant: write to it without a name");
    if (mode == ChatMode::Idea) return fail("the project has no blocks yet: describe the idea first");
    if (named.text.empty()) return fail("say what the " + named.agent + " should do: /" + named.agent + " ...");
    if (scope.kind == ChatScope::Kind::Ticket && !scope.id.empty()) {
      return {"ticket", "run", scope.id, "--agent", named.agent, "--note", named.text};
    }
    std::vector<std::string> out = {mode == ChatMode::Bug ? "debug" : "task", "--agent", named.agent};
    if (scope.kind == ChatScope::Kind::Block && !scope.id.empty()) out.insert(out.end(), {"--block", scope.id});
    out.push_back(named.text);
    return out;
  }
  auto w = words(std::string_view(t).substr(1));
  if (w.empty()) return fail("a command after '/', for example /ticket run T-0001");
  // Commands of the agents and the ones that look at their results; nothing that starts
  // servers, rewrites the schema by itself or runs benchmarks.
  static const std::set<std::string> allowed = {"task",   "debug", "ticket", "ask",  "approve", "change", "implement", "expand",
                                                "design", "test",  "check",  "cost", "view",    "notes",  "proposal", "adapt",
                                                "pin",    "now",   "remark", "request", "team", "hub",  "import", "spec"};
  if (!allowed.contains(w[0])) {
    std::string list;
    for (const auto& a : allowed) list += (list.empty() ? "" : ", ") + a;
    return fail("the chat runs these commands: " + list);
  }
  return w;
}

std::string ticket_in(const std::string& line) {
  static const std::regex re(R"((?:^|[^A-Za-z0-9_-])(T-[0-9]{4,})\b)");
  std::smatch m;
  return std::regex_search(line, m, re) ? m[1].str() : "";
}

std::string last_ticket_model(const std::string& ticket_text) {
  static const std::regex re(R"((?:^|\s)model=([A-Za-z0-9_.:-]+))");
  std::string out;
  for (const auto& line : base::split(ticket_text, '\n')) {
    if (line.empty() || line[0] != 'L') continue;  // the agents' lines of the trail: "L1 worker at=x model=y ..."
    std::smatch m;
    if (std::regex_search(line, m, re)) out = m[1].str();
  }
  return out;
}

std::vector<std::string> current_models(const project::Config& cfg) {
  std::set<std::string> out;
  auto add = [&out](const std::string& tier) {
    if (!tier.empty() && tier != "auto") out.insert(tier);
  };
  for (const auto& [role, tier] : cfg.roles) add(tier);
  for (const auto& [level, tier] : cfg.levels) add(tier);
  for (const auto& [block, tier] : cfg.block_tiers) add(tier);
  return {out.begin(), out.end()};
}

bool ai_changed(const std::string& model, const project::Config& cfg) {
  if (model.empty()) return false;
  const auto it = cfg.models.find(model);
  if (!cfg.models.empty() && it == cfg.models.end()) return true;  // gone from karkas.toml
  const auto now = current_models(cfg);
  if (std::find(now.begin(), now.end(), model) != now.end()) return false;
  // A role in "auto" goes to the models of the mode by the size of the task: the ticket's is one of them if it is
  // of the mode (an MCP client in mode mcp, an API in mode api).
  const bool any_auto = std::any_of(cfg.roles.begin(), cfg.roles.end(), [](const auto& r) { return r.second.empty() || r.second == "auto"; });
  return !(any_auto && it != cfg.models.end() && it->second.is_mcp() == cfg.mcp());
}

std::vector<std::string> changes_in(const std::string& text) {
  static const std::regex re(R"((?:^|[^A-Za-z0-9_-])(C-[0-9]{4,})\b)");
  std::vector<std::string> out;
  for (std::sregex_iterator it(text.begin(), text.end(), re), end; it != end; ++it) {
    auto id = (*it)[1].str();
    if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
  }
  return out;
}

fs::path find_karkas_cli() {
  auto cli = project::karkas_cli();  // one lookup for every part of Karkas (docs/adr/0084)
  return cli.empty() ? fs::path("karkas") : cli;
}

// --- Chat -----------------------------------------------------------------------------------

Chat::Chat(fs::path root, fs::path cli, std::function<void()> wake)
    : root_(std::move(root)), cli_(std::move(cli)), file_(root_ / ".karkas" / "chat.jsonl"), wake_(std::move(wake)) {
  auto text = base::read_file(file_);
  if (!text) return;
  for (const auto& line : base::split(*text, '\n')) {
    try {
      auto j = json::parse(line);
      entries_.push_back({kind_from(j.value("kind", "")), j.value("text", ""), j.value("mode", ""), j.value("ticket", ""),
                          j.value("ts", std::int64_t{0}), j.value("scope", ""), j.value("agent", "")});
    } catch (const json::exception&) {
    }
  }
  if (entries_.size() > kMaxEntries) entries_.erase(entries_.begin(), entries_.end() - static_cast<long>(kMaxEntries));
  serial_ = entries_.size();
}

Chat::~Chat() {
  if (busy()) {
    stop();
    if (!wait(std::chrono::seconds(5))) {
      kill();
      (void)wait(std::chrono::seconds(2));
    }
  }
  {
    std::lock_guard lk(mu_);
    quit_ = true;
  }
  if (thread_.joinable()) thread_.join();
}

void Chat::add_locked(ChatEntry e) {
  if (e.ts == 0) e.ts = base::unix_now();
  json j = {{"kind", kind_name(e.kind)}, {"text", e.text}, {"ts", e.ts}};
  if (!e.mode.empty()) j["mode"] = e.mode;
  if (!e.ticket.empty()) j["ticket"] = e.ticket;
  if (!e.scope.empty()) j["scope"] = e.scope;
  if (!e.agent.empty()) j["agent"] = e.agent;
  (void)base::append_file(file_, j.dump() + "\n");
  entries_.push_back(std::move(e));
  if (entries_.size() > kMaxEntries) entries_.erase(entries_.begin());
  ++serial_;
}

void Chat::add(ChatEntry e) {
  {
    std::lock_guard lk(mu_);
    add_locked(std::move(e));
  }
  if (wake_) wake_();
}

bool Chat::busy() const {
  std::lock_guard lk(mu_);
  return busy_;
}

std::optional<double> Chat::stopping_for() const {
  std::lock_guard lk(mu_);
  if (!busy_ || !stop_at_) return std::nullopt;
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - *stop_at_).count();
}

std::string Chat::current_ticket() const {
  std::lock_guard lk(mu_);
  return ticket_;
}

std::uint64_t Chat::serial() const {
  std::lock_guard lk(mu_);
  return serial_;
}

std::vector<ChatEntry> Chat::entries() const {
  std::lock_guard lk(mu_);
  return entries_;
}

void Chat::clear() {
  std::lock_guard lk(mu_);
  entries_.clear();
  std::error_code ec;
  fs::remove(file_, ec);
  ++serial_;
}

bool is_serve_request(std::string_view text) {
  auto words = base::trim(text);
  while (!words.empty() && std::string_view(".!\"'`").find(words.back()) != std::string_view::npos) words.remove_suffix(1);
  while (!words.empty() && std::string_view("\"'`").find(words.front()) != std::string_view::npos) words.remove_prefix(1);
  const auto low = base::to_lower(words);
  return low == kServeRequest || low == "serve karkas agents" || low == "serve the karkas turns" || low == "serve karkas turns" ||
         low == "kk_agent_next" || low == "/serve";
}

void Chat::set_discover(const models::DiscoverOptions& d) { discover_ = std::make_shared<const models::DiscoverOptions>(d); }

bool Chat::serve_agents() {
  const models::McpQueue queue(root_ / ".karkas" / "mcp");
  const auto cfg = project::load_config(root_).value_or(project::Config{});
  models::DiscoverOptions d = discover_ ? *discover_ : models::DiscoverOptions{};
  d.project_root = root_;
  const auto ready = models::launch_clients(cfg, d);
  const auto turns = queue.waiting();
  std::vector<std::string> started;
  for (const auto& t : turns) {
    auto id = models::launch_client_for(t.client, ready);
    if (id.empty()) continue;
    auto name = models::mcp_client_name(id);
    if (std::find(started.begin(), started.end(), name) == started.end()) started.push_back(std::move(name));
  }
  ChatEntry e{ChatEntry::Kind::Info, "", "", current_ticket(), 0};
  bool ok = false;
  if (turns.empty() && !busy()) {
    e.text = "no agent waits for an answer now";
  } else if (!started.empty() || (turns.empty() && !ready.empty())) {
    if (started.empty()) started.push_back(models::mcp_client_name(ready.front()));
    queue.allow_client();
    e.text = fmt::format(fmt::runtime(started.size() == 1 ? kStartsMsg : kStartMsg), base::join(started, ", "));
    ok = true;
  } else if (!turns.empty() && !turns.front().client.empty()) {
    e.kind = ChatEntry::Kind::Error;
    e.text = fmt::format(fmt::runtime(kWaitForMsg), models::mcp_client_name(turns.front().client), kServeRequest);
  } else {
    e.kind = ChatEntry::Kind::Error;
    e.text = "no AI client that Karkas can start is connected to this project: connect one in Project -> AI";
  }
  add(std::move(e));
  if (wake_) wake_();
  return ok;
}

bool Chat::send(ChatMode mode, const std::string& text, const ChatScope& scope) {
  if (is_serve_request(text)) return serve_agents();
  std::string error;
  auto args = chat_command(mode, text, &error, scope, notes_);
  std::unique_lock lk(mu_);
  if (busy_) {
    lk.unlock();
    add({ChatEntry::Kind::Error, "the previous command is still running", "", "", 0});
    return false;
  }
  // A request for a named agent reads as a request with the agent's name over it, not as a command.
  const auto named = args.empty() ? NamedAgent{} : named_agent(text);
  bool command = named.agent.empty() && !base::trim(text).empty() && base::trim(text)[0] == '/';
  add_locked({ChatEntry::Kind::User, named.agent.empty() ? std::string(base::trim(text)) : named.text, command ? "command" : notes_ ? "notes" : mode == ChatMode::Bug ? "bug" : mode == ChatMode::Idea ? "idea" : "task",
              scope.kind == ChatScope::Kind::Ticket ? scope.id : "", 0, command ? "" : scope.str(), named.agent});
  if (args.empty()) {
    add_locked({ChatEntry::Kind::Error, error, "", "", 0});
    lk.unlock();
    if (wake_) wake_();
    return false;
  }
  if (thread_.joinable()) {
    // The previous command has ended (busy_ is false): its reader is finishing.
    lk.unlock();
    thread_.join();
    lk.lock();
  }
#ifdef _WIN32
  {
    base::win::SpawnSpec sp;
    sp.argv = {cli_.string(), "--project", root_.string()};
    sp.argv.insert(sp.argv.end(), args.begin(), args.end());
    auto child = base::win::Child::spawn(sp);  // a job of its own: Kill ends the command with its builds
    if (!child) {
      add_locked({ChatEntry::Kind::Error, child.error().message, "", "", 0});
      lk.unlock();
      if (wake_) wake_();
      return false;
    }
    pid_ = child->pid();
    child_ = std::make_shared<base::win::Child>(std::move(*child));
    busy_ = true;
    stop_at_.reset();
    ticket_.clear();
    for (const auto& a : args) {
      if (auto t = ticket_in(a); !t.empty()) {
        ticket_ = t;
        break;
      }
    }
    thread_ = std::thread([this, pid = pid_] { reader(-1, -1, pid); });
    lk.unlock();
    if (wake_) wake_();
    return true;
  }
#else
  int out[2] = {-1, -1};
  int err[2] = {-1, -1};
  if (::pipe2(out, O_CLOEXEC) != 0 || ::pipe2(err, O_CLOEXEC) != 0) {
    for (int fd : {out[0], out[1], err[0], err[1]}) {
      if (fd >= 0) ::close(fd);
    }
    add_locked({ChatEntry::Kind::Error, "cannot create pipes", "", "", 0});
    return false;
  }
  std::vector<std::string> argv_s = {cli_.string(), "--project", root_.string()};
  argv_s.insert(argv_s.end(), args.begin(), args.end());
  std::vector<char*> argv;
  for (auto& a : argv_s) argv.push_back(a.data());
  argv.push_back(nullptr);
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_adddup2(&fa, out[1], 1);
  posix_spawn_file_actions_adddup2(&fa, err[1], 2);
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  // Own process group (Kill ends the command with its builds); default signal handling and
  // an empty mask whatever the GUI uses.
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);
  posix_spawnattr_setpgroup(&attr, 0);
  sigset_t def;
  sigemptyset(&def);
  for (int s : {SIGINT, SIGTERM, SIGPIPE, SIGHUP, SIGQUIT}) sigaddset(&def, s);
  posix_spawnattr_setsigdefault(&attr, &def);
  sigset_t mask;
  sigemptyset(&mask);
  posix_spawnattr_setsigmask(&attr, &mask);
  pid_t pid = 0;
  bool path_search = cli_.string().find('/') == std::string::npos;
  int rc = path_search ? posix_spawnp(&pid, argv[0], &fa, &attr, argv.data(), environ)
                       : posix_spawn(&pid, argv[0], &fa, &attr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&fa);
  posix_spawnattr_destroy(&attr);
  ::close(out[1]);
  ::close(err[1]);
  if (rc != 0) {
    ::close(out[0]);
    ::close(err[0]);
    add_locked({ChatEntry::Kind::Error, "cannot start " + cli_.string() + ": " + std::strerror(rc), "", "", 0});
    lk.unlock();
    if (wake_) wake_();
    return false;
  }
  pid_ = pid;
  busy_ = true;
  stop_at_.reset();
  ticket_.clear();
  // A command on a known ticket (/ticket run T-0003) belongs to it from the start.
  for (const auto& a : args) {
    if (auto t = ticket_in(a); !t.empty()) {
      ticket_ = t;
      break;
    }
  }
  thread_ = std::thread([this, o = out[0], e = err[0], pid] { reader(o, e, pid); });
  lk.unlock();
  if (wake_) wake_();
  return true;
#endif
}

void Chat::stop() {
  {
    std::lock_guard lk(mu_);
    if (!busy_ || pid_ <= 0 || stop_at_) return;
#ifdef _WIN32
    // No Ctrl+C for a process without this one's console: the command ends with what it started.
    if (auto* c = static_cast<base::win::Child*>(child_.get())) c->kill_tree(130);
#else
    ::kill(pid_, SIGINT);
#endif
    stop_at_ = std::chrono::steady_clock::now();
    add_locked({ChatEntry::Kind::Info, "stopping: the agents finish their journals, the ticket stays open", "", ticket_, 0});
  }
  if (wake_) wake_();
}

void Chat::kill() {
  {
    std::lock_guard lk(mu_);
    if (!busy_ || pid_ <= 0) return;
#ifdef _WIN32
    if (auto* c = static_cast<base::win::Child*>(child_.get())) c->kill_tree(137);
#else
    ::kill(-pid_, SIGKILL);
#endif
    add_locked({ChatEntry::Kind::Info, "killed", "", ticket_, 0});
  }
  if (wake_) wake_();
}

bool Chat::wait(std::chrono::milliseconds timeout) {
  auto until = std::chrono::steady_clock::now() + timeout;
  while (busy()) {
    if (std::chrono::steady_clock::now() >= until) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return true;
}

void Chat::reader(int out_fd, int err_fd, pid_t pid) {
  std::string out, err_buf;
  std::vector<std::string> errors;
  bool error_open = false;  // the last line began an error: the lines after it are the error's
  // Log lines of the CLI: the time stamp says nothing in a chat that is happening now.
  static const std::regex stamp(R"(^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d(\.\d+)? )");
  auto stderr_line = [&](std::string line) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (base::trim(line).empty()) return;
    if (line.starts_with("karkas: ")) {
      errors.push_back(line.substr(8));
      error_open = true;
      return;
    }
    // An error of several lines (the schema errors that block a ticket): one error; a log or progress line ends it.
    if (error_open && !line.starts_with("· ") && !std::regex_search(line, stamp)) {
      errors.back() += "\n" + line;
      return;
    }
    error_open = false;
    ChatEntry e;
    if (line.starts_with("· ")) {
      e.kind = ChatEntry::Kind::Progress;
      e.text = line.substr(std::string("· ").size());
    } else {
      e.kind = ChatEntry::Kind::Log;
      e.text = std::regex_replace(line, stamp, "");
    }
    std::lock_guard lk(mu_);
    if (e.kind == ChatEntry::Kind::Progress && e.text.starts_with("created ")) {
      if (auto t = ticket_in(e.text); !t.empty()) ticket_ = t;
    }
    e.ticket = ticket_;
    add_locked(std::move(e));
  };
  char buf[4096];
  bool reaped = false;
  bool quitting = false;
  bool signaled = false;  // ended by a signal (Linux)
  int exit_code = -1;     // when it exited
  auto err_chunk = [&](const char* data, std::size_t n) {
    err_buf.append(data, n);
    bool lines = false;
    for (auto nl = err_buf.find('\n'); nl != std::string::npos; nl = err_buf.find('\n')) {
      stderr_line(err_buf.substr(0, nl));
      err_buf.erase(0, nl + 1);
      lines = true;
    }
    return lines;
  };
#ifdef _WIN32
  (void)out_fd;
  (void)err_fd;
  (void)pid;
  std::shared_ptr<base::win::Child> child;
  {
    std::lock_guard lk(mu_);
    child = std::static_pointer_cast<base::win::Child>(child_);
  }
  bool out_open = child != nullptr, err_open = child != nullptr;
  int open_fds = (out_open ? 1 : 0) + (err_open ? 1 : 0);
  auto pump = [&](int timeout_ms) {
    auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    bool got = false;
    bool lines = false;
    while (true) {
      if (out_open) {
        long r = child->read_out(buf, sizeof buf);
        if (r < 0) {
          out_open = false;
          --open_fds;
        } else if (r > 0) {
          out.append(buf, static_cast<std::size_t>(r));
          got = true;
        }
      }
      if (err_open) {
        long r = child->read_err(buf, sizeof buf);
        if (r < 0) {
          err_open = false;
          --open_fds;
        } else if (r > 0) {
          lines = err_chunk(buf, static_cast<std::size_t>(r)) || lines;
          got = true;
        }
      }
      if (got || open_fds == 0 || std::chrono::steady_clock::now() >= until) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    if (lines && wake_) wake_();
    return got;
  };
  auto ended = [&] {
    if (auto code = child ? child->try_wait() : std::optional<int>(-1)) {
      exit_code = *code;
      return true;
    }
    return false;
  };
  auto finish = [&] {
    if (!reaped && !quitting && child) {
      if (auto code = child->wait()) {
        reaped = true;
        exit_code = *code;
      }
    }
  };
#else
  pollfd fds[2] = {{out_fd, POLLIN, 0}, {err_fd, POLLIN, 0}};
  int open_fds = 2;
  int status = 0;
  // Reads what is there within `timeout_ms`; false when nothing came.
  auto pump = [&](int timeout_ms) {
    int n = ::poll(fds, 2, timeout_ms);
    if (n <= 0) return false;
    bool got = false;
    bool lines = false;
    for (auto& f : fds) {
      if (f.fd < 0 || (f.revents & (POLLIN | POLLHUP | POLLERR)) == 0) continue;
      auto r = ::read(f.fd, buf, sizeof buf);
      if (r <= 0) {
        ::close(f.fd);
        f.fd = -1;
        --open_fds;
        continue;
      }
      got = true;
      if (f.fd == out_fd) {
        out.append(buf, static_cast<std::size_t>(r));
      } else {
        lines = err_chunk(buf, static_cast<std::size_t>(r)) || lines;
      }
    }
    if (lines && wake_) wake_();
    return got;
  };
  auto ended = [&] {
    if (::waitpid(pid, &status, WNOHANG) != pid) return false;
    signaled = WIFSIGNALED(status);
    exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return true;
  };
  auto finish = [&] {
    for (auto& f : fds) {
      if (f.fd >= 0) ::close(f.fd);
    }
    if (!reaped && !quitting && ::waitpid(pid, &status, 0) == pid) {
      reaped = true;
      signaled = WIFSIGNALED(status);
      exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    }
  };
#endif
  while (open_fds > 0) {
    {
      std::lock_guard lk(mu_);
      quitting = quit_;
    }
    if (quitting) break;
    pump(200);
    // The command itself has ended: take what it wrote and stop, even if a process it left
    // behind still holds the pipes.
    if (ended()) {
      reaped = true;
      while (open_fds > 0 && pump(50)) {
      }
      break;
    }
  }
  finish();
  if (!err_buf.empty()) stderr_line(err_buf);
  {
    std::lock_guard lk(mu_);
    pid_ = 0;
    child_.reset();
    std::string ticket = ticket_;
    if (auto t = ticket_in(out); !t.empty()) ticket = t;
    bool stopped = stop_at_.has_value() || (reaped && signaled) || (reaped && exit_code == 130);
    bool ok = reaped && !signaled && exit_code == 0;
    if (!base::trim(out).empty()) add_locked({ChatEntry::Kind::Result, out, "", ticket, 0});
    std::string why = base::join(errors, "\n");
    if (stopped) {
      add_locked({ChatEntry::Kind::Info, why.empty() ? "stopped" : why, "", ticket, 0});
    } else if (!ok) {
      if (why.empty()) why = reaped && !signaled && exit_code >= 0 ? "the command failed with exit code " + std::to_string(exit_code) : "the command failed";
      add_locked({ChatEntry::Kind::Error, why, "", ticket, 0});
    } else if (base::trim(out).empty()) {
      add_locked({ChatEntry::Kind::Info, "done", "", ticket, 0});
    }
    ticket_ = ticket;
    busy_ = false;
    stop_at_.reset();
  }
  if (wake_) wake_();
}

}  // namespace kk::gui
