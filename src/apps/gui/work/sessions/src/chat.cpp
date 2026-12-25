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

#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/health.hpp"
#include "kk/models/mcp_queue.hpp"
#include "kk/project/config.hpp"
#include "kk/project/conversation.hpp"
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

constexpr std::size_t kMaxEntries = 2000;
// How the chat begins a line of what the assistant says before its answer, a JSON string (`karkas talk --recorded`).
constexpr std::string_view kSaid = "» ";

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
      {"task", "gives a task to the agents at once", false},
      {"debug", "gives a bug to the agents at once", false},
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

std::vector<std::string> chat_command(const std::string& text, std::string* error, const ChatScope& scope, bool notes) {
  auto t = std::string(base::trim(text));
  const bool blocks = scope.kind == ChatScope::Kind::Block && !scope.id.empty();
  const bool ticket = scope.kind == ChatScope::Kind::Ticket && !scope.id.empty();
  auto fail = [&](const std::string& e) {
    if (error != nullptr) *error = e;
    return std::vector<std::string>{};
  };
  if (t.empty()) return fail("empty message");
  const auto first = std::string_view(t).substr(0, t.find_first_of(" \t\n"));
  if (t[0] != '/' || first.find('/', 1) != std::string_view::npos) {  // a path at the beginning is no command
    std::vector<std::string> out = {"talk", "--recorded"};
    if (blocks) out.insert(out.end(), {"--block", scope.id});
    if (ticket) out.insert(out.end(), {"--ticket", scope.id});
    out.insert(out.end(), {"--", t});  // the text may begin with a dash
    return out;
  }
  if (const auto named = named_agent(t); !named.agent.empty()) {
    // The same request, for one agent: the orchestrator picks its block (docs/adr/0072).
    if (notes) return fail("notes have one assistant: write to it without a name");
    if (named.text.empty()) return fail("say what the " + named.agent + " should do: /" + named.agent + " ...");
    if (ticket) return {"ticket", "run", scope.id, "--agent", named.agent, "--note", named.text};
    std::vector<std::string> out = {"task", "--agent", named.agent};
    if (blocks) out.insert(out.end(), {"--block", scope.id});
    out.push_back(named.text);
    return out;
  }
  if (first == "/task" || first == "/debug") {
    // The words as they are; with an option or in quotes it is the command line.
    const std::string rest(base::trim(std::string_view(t).substr(first.size())));
    if (rest.empty()) return fail("say what should be done: " + std::string(first) + " ...");
    if (rest[0] != '"' && rest[0] != '\'' && !rest.starts_with("--")) {
      std::vector<std::string> out = {std::string(first.substr(1))};
      if (blocks) out.insert(out.end(), {"--block", scope.id});
      out.insert(out.end(), {"--", rest});
      return out;
    }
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
    : root_(std::move(root)), cli_(std::move(cli)), wake_(std::move(wake)), entries_(project::load_conversation(root_)) {
  if (entries_.size() > kMaxEntries) entries_.erase(entries_.begin(), entries_.end() - static_cast<long>(kMaxEntries));
  serial_ = entries_.size();
  take_left();
}

Chat::~Chat() {
  if (!wait(std::chrono::seconds(0))) {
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
  (void)project::add_to_conversation(root_, e);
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

void Chat::look_again() {
  std::lock_guard lk(mu_);
  if (busy_ || runs_) return;  // what is said now is written by this one
  auto now = project::load_conversation(root_);
  if (now.size() > kMaxEntries) now.erase(now.begin(), now.end() - static_cast<long>(kMaxEntries));
  if (now.size() == entries_.size() && (now.empty() || now.back().text == entries_.back().text)) return;
  entries_ = std::move(now);
  ++serial_;
}

void Chat::clear() {
  std::lock_guard lk(mu_);
  entries_.clear();
  project::clear_conversation(root_);
  unsent_.clear();
  keep_unsent();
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
  ChatEntry e{.kind = ChatEntry::Kind::Info, .ticket = current_ticket()};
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

bool Chat::send(const std::string& text, const ChatScope& scope) {
  if (is_serve_request(text)) return serve_agents();
  return send(Message{.text = std::string(base::trim(text)), .scope = scope, .approve = {}});
}

bool Chat::approve(const std::string& what, const std::string& words, const ChatScope& scope) { return send(Message{.text = words, .scope = scope, .approve = what}); }

bool Chat::send(Message m) {
  {
    std::lock_guard lk(mu_);
    if (runs_) {
      if (m.text.empty()) return false;
      unsent_.push_back(std::move(m));
      keep_unsent();
      return true;
    }
  }
  return start(m);
}

std::vector<Chat::Waiting> Chat::waiting() const {
  std::lock_guard lk(mu_);
  std::vector<Waiting> out;
  for (const auto& u : unsent_) out.push_back({u.text, u.held});
  return out;
}

void Chat::let_go(std::size_t i) {
  std::lock_guard lk(mu_);
  if (i < unsent_.size()) unsent_[i].held = false;
}

bool Chat::has(std::string_view text) const {
  text = base::trim(text);
  std::lock_guard lk(mu_);
  return (runs_ && running_ == text) || std::ranges::contains(unsent_, text, &Message::text);
}

std::string Chat::take_back(std::size_t i) {
  std::lock_guard lk(mu_);
  if (i >= unsent_.size()) return {};
  auto text = std::move(unsent_[i].text);
  unsent_.erase(unsent_.begin() + static_cast<std::ptrdiff_t>(i));
  keep_unsent();
  return text;
}

void Chat::tick() {
  Message next;
  {
    std::lock_guard lk(mu_);
    const auto it = std::ranges::find(unsent_, false, &Message::held);
    if (runs_ || it == unsent_.end()) return;
    next = std::move(*it);
    unsent_.erase(it);
    keep_unsent();
  }
  (void)start(next);
}

bool Chat::start(const Message& m) {
  const auto& [text, scope, approve, held] = m;
  std::string error;
  auto args = chat_command(text, &error, scope, notes_);
  std::unique_lock lk(mu_);
  // "/tester ...", "/task ..." and "/debug ..." read as what was asked, with who got it over it, any other "/..." as the command it is.
  const auto named = args.empty() ? NamedAgent{} : named_agent(text);
  const bool talk = !args.empty() && args[0] == "talk";
  if (talk && !approve.empty()) args.insert(args.begin() + 2, {"--approve", approve});  // behind "talk --recorded"
  const bool direct = args.size() > 2 && (args[0] == "task" || args[0] == "debug") && args[args.size() - 2] == "--";
  const bool command = named.agent.empty() && !talk && !direct && base::trim(text).starts_with('/');
  add_locked({.kind = ChatEntry::Kind::User,
              .text = !named.agent.empty() ? named.text : direct ? args.back() : std::string(base::trim(text)),
              .mode = command ? "command" : direct && args[0] == "debug" ? "bug" : direct || !named.agent.empty() ? "task" : "talk",
              .ticket = scope.kind == ChatScope::Kind::Ticket ? scope.id : "",
              .scope = command ? "" : scope.str(),
              .agent = named.agent});
  if (args.empty()) {
    add_locked({.kind = ChatEntry::Kind::Error, .text = error});
    lk.unlock();
    if (wake_) wake_();
    return false;
  }
  // A command on a known ticket (/ticket run T-0003) belongs to it from the start; what a message only mentions does not count.
  auto begin = [&] {
    busy_ = runs_ = true;
    running_ = base::trim(text);
    talks_ = talk;
    stop_at_.reset();
    ticket_ = talk && scope.kind == ChatScope::Kind::Ticket ? scope.id : "";
    for (const auto& a : talk ? std::vector<std::string>{} : args) {
      if (auto t = ticket_in(a); !t.empty()) {
        ticket_ = t;
        break;
      }
    }
  };
  if (thread_.joinable()) {
    // The previous command has ended: its reader is finishing.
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
      add_locked({.kind = ChatEntry::Kind::Error, .text = child.error().message});
      lk.unlock();
      if (wake_) wake_();
      return false;
    }
    pid_ = child->pid();
    child_ = std::make_shared<base::win::Child>(std::move(*child));
    begin();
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
    add_locked({.kind = ChatEntry::Kind::Error, .text = "cannot create pipes"});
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
    add_locked({.kind = ChatEntry::Kind::Error, .text = "cannot start " + cli_.string() + ": " + std::strerror(rc)});
    lk.unlock();
    if (wake_) wake_();
    return false;
  }
  pid_ = pid;
  begin();
  thread_ = std::thread([this, o = out[0], e = err[0], pid] { reader(o, e, pid); });
  lk.unlock();
  if (wake_) wake_();
  return true;
#endif
}

void Chat::stop() {
  {
    std::lock_guard lk(mu_);
    if (!runs_ || pid_ <= 0 || stop_at_) return;
#ifdef _WIN32
    // No Ctrl+C for a process without this one's console: the command ends with what it started.
    if (auto* c = static_cast<base::win::Child*>(child_.get())) c->kill_tree(130);
#else
    ::kill(pid_, SIGINT);
#endif
    stop_at_ = std::chrono::steady_clock::now();
    if (busy_ && (!talks_ || !ticket_.empty())) {
      add_locked({.kind = ChatEntry::Kind::Info, .text = "stopping: the agents finish their journals, the ticket stays open", .ticket = ticket_});
    }
  }
  if (wake_) wake_();
}

void Chat::kill() {
  {
    std::lock_guard lk(mu_);
    if (!runs_ || pid_ <= 0) return;
#ifdef _WIN32
    if (auto* c = static_cast<base::win::Child*>(child_.get())) c->kill_tree(137);
#else
    ::kill(-pid_, SIGKILL);
#endif
    add_locked({.kind = ChatEntry::Kind::Info, .text = "killed", .ticket = ticket_});
  }
  if (wake_) wake_();
}

bool Chat::wait(std::chrono::milliseconds timeout) {
  auto until = std::chrono::steady_clock::now() + timeout;
  while (true) {
    {
      std::lock_guard lk(mu_);
      if (!runs_) return true;
    }
    if (std::chrono::steady_clock::now() >= until) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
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
    if (line.starts_with(kSaid)) {
      const auto words = json::parse(std::string_view(line).substr(kSaid.size()), nullptr, false);
      e.kind = ChatEntry::Kind::Said;
      e.mode = "talk";
      e.text = words.is_string() ? words.get<std::string>() : line;
    } else if (line.starts_with("· ")) {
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
  // What the command printed; the assistant's is its answer, whole as soon as nothing more can come (docs/adr/0098).
  auto result = [&] {
    if (base::trim(out).empty()) return false;
    std::string ticket = ticket_;
    if (auto t = talks_ ? std::string() : ticket_in(out); !t.empty()) ticket = t;
    add_locked({.kind = ChatEntry::Kind::Result, .text = talks_ ? std::string(base::trim(out)) : out, .mode = talks_ ? "talk" : "", .ticket = ticket});
    ticket_ = ticket;
    out.clear();
    return true;
  };
  bool answered = false;
  // `rest` takes what the command said before that and is still in its pipe: it comes first in the conversation.
  auto out_ended = [&](const std::function<void()>& rest) {
    if (talks_) rest();
    {
      std::lock_guard lk(mu_);
      if (!talks_ || stop_at_ || !result()) return;
      answered = true;
      busy_ = false;
    }
    if (wake_) wake_();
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
          out_ended([&] {
            for (long n = err_open ? child->read_err(buf, sizeof buf) : 0; n > 0; n = child->read_err(buf, sizeof buf)) (void)err_chunk(buf, static_cast<std::size_t>(n));
          });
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
        const bool answer = f.fd == out_fd;
        ::close(f.fd);
        f.fd = -1;
        --open_fds;
        if (answer) {
          out_ended([&] {
            while (fds[1].fd >= 0 && ::poll(&fds[1], 1, 0) > 0) {
              const auto got_now = ::read(err_fd, buf, sizeof buf);
              if (got_now <= 0) break;
              (void)err_chunk(buf, static_cast<std::size_t>(got_now));
            }
            fds[1].revents = 0;  // what the poll before saw is read
          });
        }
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
    bool stopped = stop_at_.has_value() || (reaped && signaled) || (reaped && exit_code == 130);
    bool ok = reaped && !signaled && exit_code == 0;
    const bool printed = result() || answered;
    std::string why = base::join(errors, "\n");
    if (stopped) {
      if (!answered) add_locked({.kind = ChatEntry::Kind::Info, .text = why.empty() ? "stopped" : why, .ticket = ticket_});
    } else if (!ok) {
      if (why.empty()) why = reaped && !signaled && exit_code >= 0 ? "the command failed with exit code " + std::to_string(exit_code) : "the command failed";
      add_locked({.kind = ChatEntry::Kind::Error, .text = why, .ticket = ticket_});
    } else if (!printed) {
      add_locked({.kind = ChatEntry::Kind::Info, .text = "done", .ticket = ticket_});
    }
    busy_ = runs_ = false;
    stop_at_.reset();
  }
  if (wake_) wake_();
}

}  // namespace kk::gui
