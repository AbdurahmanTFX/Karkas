// Mode mcp without a client session (docs/adr/0029): see launcher.hpp.
#include "kk/agents/launcher.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>
#ifndef _WIN32
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <iterator>
#include <nlohmann/json.hpp>
#include <regex>

#include "kk/core/json_text.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/platform.hpp"
#include "kk/core/project_files.hpp"
#include "kk/core/text.hpp"
#include "kk/llm/clients.hpp"
#include "kk/llm/health.hpp"
#include "kk/llm/presets.hpp"

#ifdef _WIN32
#include "kk/core/win_process.hpp"
#else
extern char** environ;
#endif

namespace kk::agents {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

// Whose pause it is (McpQueue::pause_until): a custom launcher serves the turns of every client, so its pause is for all.
std::string pause_of(const std::string& client) { return client == "custom" ? std::string() : client; }

// A time as the user's clock shows it: "14:05", with the day when it is not today.
std::string clock(std::int64_t ts) {
  const auto then = core::local_tm(static_cast<std::time_t>(ts));
  const auto today = core::local_tm(static_cast<std::time_t>(core::unix_now()));
  const auto time = fmt::format("{:02}:{:02}", then.tm_hour, then.tm_min);
  if (then.tm_yday == today.tm_yday && then.tm_year == today.tm_year) return time;
  return fmt::format("{}-{:02}-{:02} {}", then.tm_year + 1900, then.tm_mon + 1, then.tm_mday, time);
}

// The karkas whose `mcp --only-agent` the sessions talk to: an engine may run inside karkas-gui (docs/adr/0084).
std::string karkas_cli() {
  const auto cli = core::karkas_cli();
  return cli.empty() ? std::string("karkas") : cli.string();
}

// The MCP client a launcher's sessions are ([agents] launch claude / agy / codex / gemini / qwen / opencode, or Claude
// Code's session of launch "auto": the only one that gets the launcher's MCP config); "" for a custom command.
std::string launch_client(const core::Config& cfg) {
  if (cfg.mcp_launch == "claude" || cfg.mcp_launch == "agy" || cfg.mcp_launch == "codex" || cfg.mcp_launch == "gemini" ||
      cfg.mcp_launch == "qwen" || cfg.mcp_launch == "opencode") {
    return cfg.mcp_launch;
  }
  if (cfg.mcp_launch == "auto") return "claude";
  return {};
}

// The arguments of a session's karkas server: only the agents' turns of the project, those meant for `client`
// (ADR 0056).
json server_args(const fs::path& root, const std::string& client) {
  json a = {"--project", root.string(), "mcp", "--only-agent"};
  if (!client.empty()) {
    a.push_back("--client");
    a.push_back(client);
  }
  return a;
}

// The client that runs the models of an API tier's vendor (ADR 0076): Anthropic's in Claude Code, OpenAI's in Codex,
// Google's in Gemini CLI, Alibaba's (DashScope) in Qwen Code; "" for any other API (DeepSeek, a local server...).
std::string vendor_client(const core::ModelTier& t) {
  if (t.provider == "anthropic") return "claude";
  if (t.provider != "openai_compat") return {};
  const auto url = core::to_lower(t.base_url);
  if (url.empty() || core::contains(url, "api.openai.com")) return "codex";  // an empty base_url is OpenAI's
  if (core::contains(url, "generativelanguage.googleapis.com")) return "gemini";
  if (core::contains(url, "dashscope")) return "qwen";
  return {};
}

std::string system_prompt() {
  return "You are the model of one agent of Karkas, a program that develops this project with its own agents. Each turn "
         "shows the agent's system prompt, its tools and its messages. Answer every turn by calling kk_agent_act with the "
         "agent's tool calls, as its instructions ask, until the run ends; do nothing else.";
}

// Splits a command template into argv tokens without shell interpretation (respecting '...' and "...").
std::vector<std::string> split_command_template(std::string_view cmd) {
  std::vector<std::string> tokens;
  std::string cur;
  bool in_token = false;
  char quote = '\0';
  for (std::size_t i = 0; i < cmd.size(); ++i) {
    char c = cmd[i];
    if (quote != '\0') {
      if (c == '\\' && quote == '"' && i + 1 < cmd.size() && cmd[i + 1] == '"') {
        cur.push_back('"');
        ++i;
      } else if (c == quote) {
        quote = '\0';
      } else {
        cur.push_back(c);
      }
      in_token = true;
      continue;
    }
    if (c == '\'' || c == '"') {
      quote = c;
      in_token = true;
      continue;
    }
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (in_token) {
        tokens.push_back(std::move(cur));
        cur.clear();
        in_token = false;
      }
      continue;
    }
    cur.push_back(c);
    in_token = true;
  }
  if (in_token) tokens.push_back(std::move(cur));
  return tokens;
}

}  // namespace

fs::path RunLauncher::marker(const fs::path& root, const std::string& run) {
  return root / ".karkas" / "mcp" / "launch" / (run + ".served");
}

RunLauncher::RunLauncher(fs::path root, core::Config cfg, bool ask, std::optional<std::vector<std::string>> ready)
    : root_(std::move(root)), cfg_(std::move(cfg)), queue_(root_ / ".karkas" / "mcp"), ask_(ask), made_at_(core::unix_now()), dir_(root_ / ".karkas" / "mcp" / "launch") {
  std::error_code ec;
  // A folder outside the project: a session finds no CLAUDE.md or AGENTS.md, no files of the project to edit and no
  // memory of other sessions there (ADR 0029, 0076).
  auto tag = fmt::format("{}-{:x}", root_.filename().string(), std::hash<std::string>{}(root_.string()) & 0xffffffU);
  work_ = fs::temp_directory_path(ec) / "karkas-launch" / tag;
  fs::create_directories(dir_, ec);
  fs::create_directories(work_, ec);
  cli_ = karkas_cli();
  // The session's server says which client it serves (ADR 0056): it takes only the runs meant for that client.
  const json own = {{"type", "stdio"}, {"command", cli_}, {"args", server_args(root_, launch_client(cfg_))}};
  const json servers = {{"mcpServers", {{"karkas", own}}}};
  if (auto r = core::write_file(dir_ / "mcp.json", servers.dump(2) + "\n"); !r) spdlog::warn("launch: {}", r.error().message);
  // Launch "auto" (ADR 0076): each turn gets the client it is meant for among those of the project that start here.
  if (cfg_.mcp_launch == "auto") {
    if (ready) {
      ready_ = std::move(*ready);
    } else {
      llm::DiscoverOptions d;
      d.project_root = root_;
      ready_ = llm::launch_clients(cfg_, d);
    }
  }
  // Gemini CLI, Qwen Code and OpenCode read the config of the folder they start in: the karkas server there serves only
  // the agents' turns meant for that client, in place of the one in the user's or the project's own config (ADR 0076).
  // Claude Code gets mcp.json above, Codex its server with -c (command_for), Antigravity reads only the user's config.
  const auto clients = cfg_.mcp_launch == "auto" ? ready_ : std::vector<std::string>{cfg_.mcp_launch};
  for (const auto& c : clients) {
    fs::path at;
    json file;
    if (c == "gemini" || c == "qwen") {
      at = work_ / ("." + c) / "settings.json";
      file = {{"mcpServers", {{"karkas", {{"command", cli_}, {"args", server_args(root_, c)}}}}}};
    } else if (c == "opencode") {
      json command = json::array({cli_});
      for (const auto& a : server_args(root_, c)) command.push_back(a);
      at = work_ / "opencode.json";
      file = {{"$schema", "https://opencode.ai/config.json"},
              {"mcp", {{"karkas", {{"type", "local"}, {"command", command}, {"enabled", true}}}}}};
    } else {
      continue;
    }
    fs::create_directories(at.parent_path(), ec);
    if (auto r = core::write_file(at, file.dump(2) + "\n"); !r) spdlog::warn("launch: {}", r.error().message);
  }
}

RunLauncher::~RunLauncher() { stop(); }

std::string RunLauncher::client_for(const llm::McpTurn& t) const {
  if (cfg_.mcp_launch == "custom") return "custom";  // a custom launcher has no client and serves all
  if (cfg_.mcp_launch == "auto") return llm::launch_client_for(t.client, ready_);
  // A named launcher serves the runs meant for any client and for its own (ADR 0056).
  const std::string own = launch_client(cfg_);
  return own.empty() || (!t.client.empty() && t.client != own) ? std::string() : own;
}

std::vector<std::string> RunLauncher::command_for(const llm::McpTurn& t, const std::string& model) const {
  const std::string client = client_for(t);
  if (client.empty()) return {};
  std::string prompt = fmt::format(
      "Serve Karkas run {} to its end: call kk_agent_next(run=\"{}\"), then answer each turn with kk_agent_act until an "
      "answer says the run ended; then stop.",
      t.run, t.run);
  // What Claude Code's flags enforce (only the two tools) the other clients are told (ADR 0076).
  if (client != "claude") {
    prompt += " Use only kk_agent_next and kk_agent_act of the karkas MCP server: no other tool, no command, no edit "
              "of a file.";
  }
  const std::string mcp_cfg = (dir_ / "mcp.json").string();
  // An API tier's model (in mode mcp its turns go to a client too) is a model of its vendor: only that vendor's client
  // runs it, another runs its own (`agy --model deepseek-chat` would not start). A command of the user's takes it as it
  // is (ADR 0076).
  const auto* tier = cfg_.tier(t.tier);
  const bool foreign = client != "custom" && tier != nullptr && !tier->is_mcp() && vendor_client(*tier) != client;
  const std::string mdl = foreign ? std::string() : (model.empty() ? t.model : model);
  // The binary of a client: [agents] launch_command names Claude Code's, or the one of the client the config names.
  auto bin = [&](const char* id) {
    const bool own = cfg_.mcp_launch == id && !cfg_.mcp_launch_command.empty() && cfg_.mcp_launch_command != "claude";
    return own ? cfg_.mcp_launch_command : std::string(id);
  };
  const bool own_model = !mdl.empty() && mdl != t.tier;

  if (client == "custom") {
    auto tokens = split_command_template(cfg_.mcp_launch_template);
    for (auto& tok : tokens) {
      tok = core::replace_all(tok, "{prompt}", prompt);
      tok = core::replace_all(tok, "{model}", mdl);
      tok = core::replace_all(tok, "{tier}", t.tier);
      tok = core::replace_all(tok, "{run}", t.run);
      tok = core::replace_all(tok, "{mcp_config}", mcp_cfg);
      tok = core::replace_all(tok, "{project}", root_.string());
    }
    return tokens;
  }

  if (client == "codex") {
    // Experimental headless Codex CLI launcher (docs/adr/0055). Outside the project it is in no git repository; its
    // karkas server comes with -c, in place of the one of the user's ~/.codex/config.toml (ADR 0076).
    std::vector<std::string> a = {bin("codex"),
                                  "exec",
                                  "--full-auto",
                                  "--skip-git-repo-check",
                                  "--json",  // its events name the tokens (ADR 0091)
                                  "-c",
                                  "mcp_servers.karkas.command=" + json(cli_).dump(),
                                  "-c",
                                  "mcp_servers.karkas.args=" + server_args(root_, "codex").dump()};
    if (own_model) {
      a.emplace_back("-m");
      a.push_back(mdl);
    }
    a.push_back(prompt);
    return a;
  }

  if (client == "gemini" || client == "qwen") {
    // Experimental headless Gemini CLI launcher (docs/adr/0055); Qwen Code is its fork, with the same flags (ADR 0076).
    // Each finds its karkas server in the settings.json of the working folder (the constructor).
    std::vector<std::string> a = {bin(client == "gemini" ? "gemini" : "qwen"), "-p", prompt, "--yolo",
                                  "--output-format", "stream-json"};  // its last line names the tokens (ADR 0091)
    if (own_model) {
      a.emplace_back("-m");
      a.push_back(mdl);
    }
    return a;
  }

  if (client == "agy") {
    // Antigravity CLI in print mode (ADR 0076): it starts the karkas server of the user's MCP config (`karkas ai connect
    // agy`), which the environment of the session sends to this project and limits to the two tools (ADR 0090).
    std::vector<std::string> a = {bin("agy"), "-p", prompt, "--dangerously-skip-permissions", "--disable-slash-commands",
                                  "--output-format", "json"};  // its result names the tokens (ADR 0090)
    if (own_model) {
      a.emplace_back("--model");
      a.push_back(mdl);
    }
    return a;
  }

  if (client == "opencode") {
    // Experimental: OpenCode's non-interactive run (ADR 0076), with the karkas server of the working folder's
    // opencode.json (the constructor).
    std::vector<std::string> a = {bin("opencode"), "run", "--format", "json"};  // its events name tokens and cost (ADR 0091)
    if (own_model) {
      a.emplace_back("--model");
      a.push_back(mdl);
    }
    a.push_back(prompt);
    return a;
  }

  if (client != "claude") return {};
  std::vector<std::string> a = {
      cfg_.mcp_launch_command.empty() ? std::string("claude") : cfg_.mcp_launch_command,
      "-p",
      prompt,
      "--output-format",
      "stream-json",
      "--verbose",
      "--mcp-config",
      mcp_cfg,
      "--strict-mcp-config",
      "--setting-sources",
      "local",
      "--tools",
      "",
      "--allowedTools",
      "mcp__karkas__kk_agent_next",
      "mcp__karkas__kk_agent_act",
      "--system-prompt",
      system_prompt(),
      "--disable-slash-commands"};
  // An MCP tier without a model (its client's own choice, ADR 0056): the session runs Claude Code's default model.
  if (!mdl.empty()) a.insert(a.begin() + 3, {"--model", mdl});
  if (cfg_.mcp_launch_budget_usd > 0) {
    a.emplace_back("--max-budget-usd");
    a.push_back(fmt::format("{}", cfg_.mcp_launch_budget_usd));
  }
  return a;
}

std::vector<std::string> RunLauncher::session_environment(const fs::path& cwd, const fs::path& program_dir) {
  std::vector<std::string> env;
  const std::string sep(1, core::path_list_separator());
  for (const auto& kv : core::environment()) {
    std::string_view v(kv);
    if (v.starts_with("ANTHROPIC_API_KEY=") || v.starts_with("ANTHROPIC_AUTH_TOKEN=") || v.starts_with("MCP_TIMEOUT=") ||
        v.starts_with("MCP_TOOL_TIMEOUT=")) {
      continue;
    }
    // The PWD of the program that starts the session names another folder: `opencode run` would change to it and
    // serve the karkas of the project found there (ADR 0076).
    if (!cwd.empty() && (v.starts_with("PWD=") || v.starts_with("OLDPWD="))) continue;
    // A client found outside PATH (fnm, npm): what it starts itself (node) is next to it (ADR 0084). Windows: "Path=".
    if (const auto eq = v.find('='); !program_dir.empty() && eq != std::string_view::npos && core::to_lower(v.substr(0, eq)) == "path") {
      env.push_back(std::string(v.substr(0, eq + 1)) + program_dir.string() + sep + std::string(v.substr(eq + 1)));
      continue;
    }
    env.emplace_back(v);
  }
  if (!cwd.empty()) env.push_back("PWD=" + cwd.string());
  env.emplace_back("MCP_TIMEOUT=300000");
  env.emplace_back("MCP_TOOL_TIMEOUT=900000");
  return env;
}

std::vector<std::string> RunLauncher::launched() const {
  std::lock_guard lk(mu_);
  std::vector<std::string> out;
  for (const auto& [run, s] : sessions_) out.push_back(run);
  return out;
}

void RunLauncher::start() {
  if (thread_.joinable()) return;
  stop_ = false;
  thread_ = std::thread([this] { watch(); });
}

bool RunLauncher::settle(int timeout_s) {
  auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(std::max(0, timeout_s));
  while (true) {
    {
      std::lock_guard lk(mu_);
      reap();
      bool any = false;
      for (const auto& [run, s] : sessions_) any = any || s.running;
      if (!any) return true;
    }
    if (std::chrono::steady_clock::now() >= deadline) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
}

void RunLauncher::stop() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
  // The engine has ended its runs: their sessions end by themselves; a moment for that, then they are ended.
  auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (std::chrono::steady_clock::now() < deadline) {
    {
      std::lock_guard lk(mu_);
      reap();
      bool any = false;
      for (const auto& [run, s] : sessions_) any = any || s.running;
      if (!any) return;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
  std::lock_guard lk(mu_);
  for (auto& [run, s] : sessions_) {
    if (!s.running) continue;
#ifdef _WIN32
    if (auto* c = static_cast<core::win::Child*>(s.process.get())) c->kill_tree();  // with the MCP server it started
    s.running = false;
    spdlog::warn("launch: the session of run {} was ended with its ticket", run);
#else
    ::kill(-s.pid, SIGTERM);  // its own process group: the session and the MCP server it started
    for (int i = 0; i < 20 && ::waitpid(s.pid, nullptr, WNOHANG) == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (::waitpid(s.pid, nullptr, WNOHANG) == 0) {
      ::kill(-s.pid, SIGKILL);
      ::waitpid(s.pid, nullptr, 0);
    }
    s.running = false;
    spdlog::warn("launch: the session of run {} was ended with its ticket", run);
#endif
  }
}

void RunLauncher::watch() {
  while (!stop_) {
    {
      std::lock_guard lk(mu_);
      reap();
      auto now = core::unix_now();
      const bool held = ask_ && queue_.client_allowed_at() < made_at_;
      for (const auto& t : held ? std::vector<llm::McpTurn>{} : queue_.waiting()) {
        if (t.taken || now - t.ts < kGraceS) continue;
        // A run meant for a client that does not start here is left to it (ADR 0056, 0076), and that is said once.
        const auto client = client_for(t);
        if (const auto until = client.empty() ? 0 : queue_.paused_until(pause_of(client)); until > now) {
          const std::string back = fmt::format("{} has no quota until {} (it is back earlier: delete .karkas/mcp/paused/{})",
                                               client == "custom" ? "The client" : llm::mcp_client_name(client), clock(until), client == "custom" ? "any" : client);
          if (until - now > quota_wait_max_s) {
            queue_.fail(t.id, back + ". Give the agents another AI (karkas-gui: Project -> Who works where) and continue, or continue then");
          } else if (told_.insert(t.run).second) {
            spdlog::warn("launch: {}: run {} waits and goes on by itself then (to go on now with another AI: stop the ticket, karkas-gui: Project -> Who works where, continue)", back, t.run);
          }
          continue;
        } else if (until != 0) {
          queue_.pause_until(0, pause_of(client));
          told_.erase(t.run);
        }
        if (client.empty()) {
          if (told_.insert(t.run).second) {
            spdlog::warn("launch: run {} waits for {}, which Karkas cannot start here (not installed, not connected to this "
                         "project, or without a command line): open it on this project and ask it to serve the karkas agents, or "
                         "give the agents another AI (karkas-gui: Project -> Who works where)",
                         t.run, t.client.empty() ? std::string("an MCP client") : llm::mcp_client_name(t.client));
          }
          continue;
        }
        if (auto it = sessions_.find(t.run); it != sessions_.end()) {
          auto& s = it->second;
          if (s.running) {
            if (!s.told_slow && now - s.started >= slow_start_s) {
              s.told_slow = true;
              spdlog::warn("launch: the {} session of run {} runs for {} s and has not taken its turn yet (its output: {})",
                           s.client, t.run, now - s.started, (dir_ / t.run).string());
            }
            continue;
          }
          if (now < s.not_before) continue;  // its client had no connection a moment ago
          if (s.launches >= 2) {
            if (t.id == s.turn) {  // two sessions, and the turn both were started for still waits
              give_up(t.run, s);
              continue;
            }
            s.launches = 1;  // the last one answered turns before it ended: another goes on from here (ADR 0084)
          }
        } else {
          // Claimed atomically: another launcher (the GUI's engine next to a terminal's) may serve the run.
          auto m = marker(root_, t.run);
          if (!core::create_exclusive(m)) continue;
        }
        launch(t);
      }
    }
    for (int i = 0; i < 5 && !stop_; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

// No session serves the run: its turn fails now and says why, in place of waiting for mcp_wait_s for a client that does
// not come (docs/adr/0084).
void RunLauncher::give_up(const std::string& run, const Session& s) {
  const std::string name = s.client.empty() || s.client == "custom" ? std::string("The client") : llm::mcp_client_name(s.client);
  std::string reason = fmt::format(
      "{} was started twice for this run and did not answer its turn{}. See `karkas ai` (can it start Karkas?), open it once "
      "by hand (a login, a question it asks), or give the agents another AI (karkas-gui: Project -> Who works where); then continue",
      name, s.last_words.empty() ? std::string() : fmt::format(": \"{}\"", s.last_words));
  if (s.network_fails > 0) {
    reason = fmt::format("{} has no connection to its server: \"{}\" ({} tries). Check the network, then continue", name,
                         s.network_words, s.network_fails + s.launches);
  }
  spdlog::warn("launch: no session starts for run {} again: the run stops", run);
  for (const auto& t : queue_.waiting()) {
    if (t.run == run) queue_.fail(t.id, reason);
  }
}

void RunLauncher::launch(const llm::McpTurn& t) {
  const std::string model = [&] {
    auto it = sessions_.find(t.run);
    return it != sessions_.end() && !it->second.model_override.empty() ? it->second.model_override : t.model;
  }();
  auto args = command_for(t, model);
  if (args.empty() || args[0].empty()) {
    spdlog::warn("launch: empty command for run {} (check [agents] launch / launch_template)", t.run);
    auto& s = sessions_[t.run];
    ++s.launches;
    s.turn = t.id;
    s.last_words = "its command is empty: check [agents] launch / launch_template";
    s.running = false;
    return;
  }
  // The program itself: PATH of a program started from the desktop may not name where npm or fnm put it (ADR 0084).
  fs::path program_dir;
  if (const auto program = llm::find_client_program(args[0]); !program.empty() && program != args[0]) {
    args[0] = program;
    program_dir = fs::path(program).parent_path();
  }
  std::string named_model;
  if (auto flag = std::find_if(args.begin(), args.end(), [](const std::string& a) { return a == "--model" || a == "-m"; });
      flag != args.end() && std::next(flag) != args.end()) {
    named_model = *std::next(flag);
  }
  // Every session starts outside the project and finds its karkas server there (the constructor, ADR 0076); its PWD
  // says so too.
  const std::string client = client_for(t);
  const fs::path& cwd = work_;
  auto env = session_environment(cwd, program_dir);
  env.push_back(std::string(llm::kServeProject) + "=" + root_.string());
  env.push_back(std::string(llm::kServeClient) + "=" + (client == "custom" ? std::string() : client));
#ifdef _WIN32
  {
    auto log = dir_ / t.run;
    auto err = dir_ / (t.run + ".err");
    std::error_code size_ec;
    const auto log_size = fs::file_size(log, size_ec);
    std::error_code err_ec;
    const auto err_size = fs::file_size(err, err_ec);
    core::win::SpawnSpec sp;
    sp.argv = args;
    sp.cwd = cwd;
    sp.env = env;
    sp.out = core::win::SpawnSpec::Io::File;
    sp.out_file = log;
    sp.err = core::win::SpawnSpec::Io::File;
    sp.err_file = err;
    auto child = core::win::Child::spawn(sp);  // in a job of its own: stop() ends it with its MCP server
    auto& s = sessions_[t.run];
    ++s.launches;
    s.log_from = size_ec ? 0 : log_size;
    s.err_from = err_ec ? 0 : err_size;
    s.client = client;
    s.turn = t.id;
    s.started = core::unix_now();
    s.told_slow = false;
    if (!child) {
      spdlog::warn("launch: cannot start {} for run {}: {}", args[0], t.run, child.error().message);
      s.last_words = child.error().message;
      s.running = false;
      return;
    }
    s.pid = child->pid();
    s.process = std::make_shared<core::win::Child>(std::move(*child));
    s.model = model;
    s.named_model = named_model;
    s.running = true;
    spdlog::info("launch: {} serves run {} ({} {}, {}, pid {})", args[0], t.run, t.role, t.block, model, s.pid);
    return;
  }
#else
  std::vector<char*> argv;
  for (auto& a : args) argv.push_back(a.data());
  argv.push_back(nullptr);
  std::vector<char*> envp;
  for (auto& e : env) envp.push_back(e.data());
  envp.push_back(nullptr);
  auto log = dir_ / t.run;  // the run's journal name: <...>.jsonl, here the session's stream-json
  auto err = dir_ / (t.run + ".err");
  std::error_code size_ec;
  const auto log_size = fs::file_size(log, size_ec);
  const std::uintmax_t log_from = size_ec ? 0 : log_size;  // before the session writes to it
  std::error_code err_ec;
  const auto err_size = fs::file_size(err, err_ec);
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_addopen(&fa, 1, log.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
  posix_spawn_file_actions_addopen(&fa, 2, err.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
  posix_spawn_file_actions_addchdir_np(&fa, cwd.c_str());
  posix_spawnattr_t at;
  posix_spawnattr_init(&at);
  posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSID);  // its own group: stop() ends it with its MCP server
  pid_t pid = 0;
  int rc = posix_spawnp(&pid, argv[0], &fa, &at, argv.data(), envp.data());
  posix_spawn_file_actions_destroy(&fa);
  posix_spawnattr_destroy(&at);
  auto& s = sessions_[t.run];
  ++s.launches;
  s.log_from = log_from;
  s.err_from = err_ec ? 0 : err_size;
  s.client = client;
  s.turn = t.id;
  s.started = core::unix_now();
  s.told_slow = false;
  if (rc != 0) {
    spdlog::warn("launch: cannot start {} for run {}: {}", args[0], t.run, std::strerror(rc));
    s.last_words = fmt::format("cannot start {}: {}", args[0], std::strerror(rc));
    s.running = false;
    return;
  }
  s.pid = pid;
  s.model = model;
  s.named_model = named_model;
  s.running = true;
  spdlog::info("launch: {} serves run {} ({} {}, {}, pid {})", args[0], t.run, t.role, t.block, model, pid);
#endif
}

void RunLauncher::reap() {
  for (auto& [run, s] : sessions_) {
    if (!s.running) continue;
#ifdef _WIN32
    auto* child = static_cast<core::win::Child*>(s.process.get());
    auto code = child != nullptr ? child->try_wait() : std::optional<int>(-1);
    if (!code) continue;
    const int exit_code = *code;
#else
    int status = 0;
    if (::waitpid(s.pid, &status, WNOHANG) != s.pid) continue;
    const int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
    s.running = false;
    auto line = result_line(run, s.log_from);
    if (auto limit = usage_limit(line); !limit.empty()) {
      if (s.launches > 0) --s.launches;  // the try does not count
      if (queue_.paused_until(pause_of(s.client)) == 0) {
        told_.insert(run);  // said here
        spdlog::warn("launch: the claude.ai usage limit is reached (\"{}\"): no session starts for {} s, then one tries "
                     "again; the turns wait",
                     limit, limit_pause_s(limit, core::unix_now()));
      }
      queue_.pause_until(core::unix_now() + limit_pause_s(limit, core::unix_now()), pause_of(s.client));
    } else if (auto refused = refusal(line); !refused.empty() && !stronger_model(s.model).empty()) {
      auto next = stronger_model(s.model);
      spdlog::warn("launch: {} refused run {} (\"{}\"): it goes on with {}", s.model, run,
                   refused.substr(0, std::min<std::size_t>(refused.size(), 160)), next);
      record_cost(run, s, line);
      s.model_override = next;
      if (s.launches > 0) --s.launches;  // the try does not count
    } else {
      // A session that failed says why, in the chat and the terminal of the command: the last line of its stderr (a model
      // that is gone, a login that ran out, ADR 0076). One that ends without an error and leaves its turn waiting says it
      // in its answer ("the tools kk_agent_next and kk_agent_act are not available", ADR 0084).
      auto err = core::read_file(dir_ / (run + ".err")).value_or("");
      const auto err_line = error_line(s.err_from < err.size() ? std::string_view(err).substr(s.err_from) : std::string_view());
      const auto said = answer_line(run, s.log_from);
      const auto& why = exit_code != 0 ? (err_line.empty() ? said : err_line) : (said.empty() ? err_line : said);
      s.last_words = short_error(why);
      // The quota of the client's plan does not come back in a second, nor in the wait of a turn: the run stops at
      // once and says so, instead of a try more and half an hour of waiting for "did not answer" (ADR 0083).
      if (auto quota = exit_code != 0 ? quota_reached(why) : std::string(); !quota.empty()) {
        // It says when it comes back: until then no session of this client starts, for this run or a later one. Within
        // quota_wait_max_s the run waits for it, its work stays (docs/adr/0085).
        const auto in = quota_reset_s(quota);
        const auto until = core::unix_now() + (in > 0 ? in + quota_margin_s : limit_retry_s);
        queue_.pause_until(until, pause_of(s.client));
        if (in > 0 && in <= quota_wait_max_s) {
          if (s.launches > 0) --s.launches;  // the try does not count
          record_cost(run, s, line);
          for (const auto& t : queue_.waiting()) {
            if (t.run == run && t.taken) queue_.release(t.id);
          }
          told_.erase(run);  // watch() says it
          continue;
        }
        const std::string name = s.client.empty() || s.client == "custom" ? std::string("the client") : llm::mcp_client_name(s.client);
        const std::string reason = fmt::format(
            "{} reached the limit of its subscription: \"{}\". Give the agents another AI (karkas-gui: Project -> Who works "
            "where) and continue, or continue when the limit resets{}",
            name, quota, in > 0 ? " (" + clock(until) + ")" : std::string());
        spdlog::warn("launch: the {} session of run {} ended on the limit of its subscription (\"{}\"): the run stops",
                     s.client.empty() ? "client" : s.client, run, quota);
        record_cost(run, s, line);
        for (const auto& t : queue_.waiting()) {
          if (t.run == run) queue_.fail(t.id, reason);
        }
        continue;
      }
      const auto turns = queue_.waiting();
      const bool unanswered = std::any_of(turns.begin(), turns.end(), [&, r = run, id = s.turn](const llm::McpTurn& t) { return t.run == r && t.id == id; });
      if (!unanswered) {  // it answered at least the turn it was started for: an earlier trouble is over
        s.network_fails = 0;
        s.network_words.clear();
      }
      // No connection: it comes back in its own time, so the tries are spread and do not count as the client's failure. What
      // a client says once it was cut off ("you must specify a valid model") is the same trouble in other words.
      if (exit_code != 0) {
        auto lost = network_lost(s.err_from < err.size() ? std::string_view(err).substr(s.err_from) : std::string_view());
        if (lost.empty()) lost = connection_failed(line);
        if (s.network_words.empty()) s.network_words = lost;
        if (!s.network_words.empty() && s.network_fails < network_tries) {
          ++s.network_fails;
          if (s.launches > 0) --s.launches;
          s.not_before = core::unix_now() + network_wait_s;
          spdlog::warn("launch: {} has no connection (\"{}\"): run {} waits {} s, then another session starts (try {} of {})",
                       s.client.empty() ? "the client" : s.client, s.network_words, run, network_wait_s, s.network_fails, network_tries);
        }
      }
      if (exit_code != 0 || unanswered) {
        spdlog::warn("launch: the {} session of run {} ended with exit {}{}{}", s.client.empty() ? "client" : s.client, run, exit_code,
                     unanswered ? " and left its turn unanswered" : "", why.empty() ? std::string() : fmt::format(": \"{}\"", s.last_words));
      } else {
        spdlog::info("launch: the session of run {} ended (exit {})", run, exit_code);
      }
      record_cost(run, s, line);
    }
    // A turn the session took and never answered goes back to waiting: the next session takes it.
    for (const auto& t : queue_.waiting()) {
      if (t.run == run && t.taken) queue_.release(t.id);
    }
  }
}

std::string RunLauncher::result_line(const std::string& run, std::uintmax_t from) const {
  auto text = core::read_file(dir_ / run);
  if (!text) return {};
  if (from > 0) *text = from < text->size() ? text->substr(from) : std::string();
  return session_result(*text);
}

std::string RunLauncher::answer_line(const std::string& run, std::uintmax_t from) const {
  auto text = core::read_file(dir_ / run);
  if (!text) return {};
  if (from > 0) *text = from < text->size() ? text->substr(from) : std::string();
  // Claude Code's stream: the text of its result line; another client's output: its last line.
  const auto result = result_line(run, from);
  return result.empty() ? error_line(*text) : answer_of(result);
}

std::string RunLauncher::answer_of(const std::string& result_line) {
  auto j = json::parse(result_line, nullptr, false);
  if (!j.is_object() || !j.contains("result") || !j["result"].is_string()) return {};
  const auto text = j["result"].get<std::string>();
  if (!j.contains("is_error") || j["is_error"] != true) return error_line(text);
  for (const auto& l : core::split(text, '\n')) {
    if (auto first = error_line(l); !first.empty()) return first;
  }
  return {};
}

namespace {

std::int64_t count_of(const json& o, const char* k) { return o.is_object() && o.contains(k) && o[k].is_number() ? o[k].get<std::int64_t>() : std::int64_t{0}; }
const json& part_of(const json& o, const char* k) {
  static const json kNone = json::object();
  return o.is_object() && o.contains(k) && o[k].is_object() ? o[k] : kNone;
}
// {"error": "words"} or {"error": {"message": "words"}}
std::string error_of(const json& o) {
  auto words = core::json_str(o, "error");
  return words.empty() ? core::json_str(part_of(o, "error"), "message") : words;
}

// What a client reports of one session, in the words of Claude Code's result line: the input without what the cache gave
// or took, the output with the thinking in it.
struct Reported {
  bool failed = false;
  std::string words, model;
  std::int64_t input = 0, output = 0, cache_read = 0, cache_write = 0, ms = 0, turns = 0;
  double usd = 0;

  [[nodiscard]] std::string line() const {
    json j = {{"type", "result"},
              {"is_error", failed},
              {"result", words},
              {"duration_ms", ms},
              {"num_turns", turns},
              {"usage",
               {{"input_tokens", std::max<std::int64_t>(input, 0)},
                {"output_tokens", output},
                {"cache_read_input_tokens", cache_read},
                {"cache_creation_input_tokens", cache_write}}}};
    if (!model.empty()) j["model"] = model;
    if (usd > 0) j["total_cost_usd"] = usd;
    return core::dump_json(j);
  }
};

// Antigravity, `agy -p --output-format json`: one line at the end.
std::optional<Reported> agy_report(const json& j) {
  if (!j.contains("conversation_id") || core::json_str(j, "status").empty() || !j.contains("usage")) return std::nullopt;
  const auto& u = part_of(j, "usage");
  Reported r;
  r.failed = core::json_str(j, "status") != "SUCCESS";
  r.words = r.failed ? error_of(j) : std::string();
  if (r.words.empty()) r.words = core::json_str(j, "response");
  if (j.contains("duration_seconds") && j["duration_seconds"].is_number()) r.ms = static_cast<std::int64_t>(j["duration_seconds"].get<double>() * 1000.0 + 0.5);
  r.turns = count_of(j, "num_turns");
  r.input = count_of(u, "input_tokens");  // the cache reads are counted apart
  r.output = count_of(u, "output_tokens");
  r.cache_read = count_of(u, "cache_read_tokens");
  return r;
}

// Gemini CLI, `--output-format stream-json`: its last line, {"type":"result","status":...,"stats":{...}}. Its input has the
// cache in it, its output not the thinking; the total has everything.
std::optional<Reported> gemini_report(const json& j) {
  if (core::json_str(j, "type") != "result" || !j.contains("stats") || j.contains("usage")) return std::nullopt;
  const auto& st = part_of(j, "stats");
  Reported r;
  r.failed = core::json_str(j, "status") == "error";
  r.words = error_of(j);
  r.ms = count_of(st, "duration_ms");
  const auto shown = count_of(st, "input_tokens");
  r.cache_read = count_of(st, "cached");
  r.input = shown - r.cache_read;
  r.output = std::max(count_of(st, "output_tokens"), count_of(st, "total_tokens") - shown);
  std::int64_t most = -1;  // it may ask a small model on the side: the one that did the work names the price
  for (const auto& [name, m] : part_of(st, "models").items()) {
    if (const auto n = count_of(m, "total_tokens"); n > most) {
      most = n;
      r.model = name;
    }
  }
  return r;
}

// Qwen Code, `--output-format stream-json`: Claude Code's result line, but the input has the cache in it and the words of an
// error lie in "error". Claude Code's own line has no total of tokens.
std::optional<Reported> qwen_report(const json& j) {
  const auto& u = part_of(j, "usage");
  const bool own_error = j.contains("error") && !j.contains("result");
  if (core::json_str(j, "type") != "result" || j.contains("total_cost_usd") || (!u.contains("total_tokens") && !own_error)) return std::nullopt;
  Reported r;
  r.failed = j.contains("is_error") && j["is_error"] == true;
  r.words = r.failed ? error_of(j) : core::json_str(j, "result");
  r.ms = count_of(j, "duration_ms");
  r.turns = count_of(j, "num_turns");
  const auto shown = count_of(u, "input_tokens");
  r.cache_read = count_of(u, "cache_read_input_tokens");
  r.input = shown - r.cache_read;
  r.output = std::max(count_of(u, "output_tokens"), count_of(u, "total_tokens") - shown);
  return r;
}

// Clients without a line at the end: Codex (`exec --json`: usage with every turn.completed, the cache inside the input) and
// OpenCode (`run --format json`: tokens and cost with every step_finish, the thinking apart).
std::optional<Reported> events_report(const std::vector<std::string>& lines) {
  Reported r;
  bool any = false;
  for (const auto& line : lines) {
    if (!line.starts_with('{')) continue;
    const auto j = json::parse(line, nullptr, false);
    if (!j.is_object()) continue;
    const auto type = core::json_str(j, "type");
    const auto& part = part_of(j, "part");
    if (type == "turn.completed") {
      const auto& u = part_of(j, "usage");
      const auto read = count_of(u, "cached_input_tokens"), wrote = count_of(u, "cache_write_input_tokens");
      r.input += count_of(u, "input_tokens") - read - wrote;
      r.output += count_of(u, "output_tokens");
      r.cache_read += read;
      r.cache_write += wrote;
      ++r.turns;
      r.failed = false;
      any = true;
    } else if (type == "step_finish" && part.contains("tokens")) {
      const auto& t = part_of(part, "tokens");
      r.input += count_of(t, "input");
      r.output += count_of(t, "output") + count_of(t, "reasoning");
      r.cache_read += count_of(part_of(t, "cache"), "read");
      r.cache_write += count_of(part_of(t, "cache"), "write");
      if (part.contains("cost") && part["cost"].is_number()) r.usd += part["cost"].get<double>();
      ++r.turns;
      any = true;
    } else if (type == "turn.failed" || (type == "error" && !error_of(j).empty())) {
      r.failed = true;
      r.words = error_of(j);
      any = true;
    } else if (type == "item.completed" && core::json_str(part_of(j, "item"), "type") == "agent_message") {
      r.words = core::json_str(part_of(j, "item"), "text");
    } else if (type == "text" && !core::json_str(part, "text").empty()) {
      r.words = core::json_str(part, "text");
    }
  }
  return any ? std::optional<Reported>(std::move(r)) : std::nullopt;
}

}  // namespace

std::string RunLauncher::session_result(const std::string& output) {
  const auto lines = core::split(output, '\n');
  for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
    const bool result = it->find("\"type\":\"result\"") != std::string::npos;
    if (!result && (!it->starts_with('{') || it->find("\"conversation_id\"") == std::string::npos)) continue;
    const auto j = json::parse(*it, nullptr, false);
    if (!j.is_object()) {
      if (result) return *it;
      continue;
    }
    for (const auto& report : {agy_report(j), gemini_report(j), qwen_report(j)}) {
      if (report) return report->line();
    }
    if (result) return *it;
  }
  const auto events = events_report(lines);
  return events ? events->line() : std::string();
}

std::string RunLauncher::connection_failed(const std::string& result_line) {
  auto j = json::parse(result_line, nullptr, false);
  if (!j.is_object() || !j.contains("is_error") || j["is_error"] != true) return {};
  const bool said = j.contains("api_error") && j["api_error"] == "connection_failed";
  const auto text = answer_of(result_line);
  return said ? (text.empty() ? std::string("connection_failed") : text) : network_lost(text);
}

std::string RunLauncher::error_line(std::string_view text) {
  std::string last;
  for (const auto& line : core::split(text, '\n')) {
    std::string clean;
    for (std::size_t i = 0; i < line.size(); ++i) {
      if (line[i] == '\x1b') {  // a terminal's escape: CSI (ESC [ ... final byte), OSC (ESC ] ... BEL), or ESC + one
        if (i + 1 < line.size() && line[i + 1] == '[') {
          for (i += 2; i < line.size() && (line[i] < '@' || line[i] > '~'); ++i) {
          }
        } else if (i + 1 < line.size() && line[i + 1] == ']') {
          for (i += 2; i < line.size() && line[i] != '\a'; ++i) {
          }
        } else {
          ++i;
        }
        continue;
      }
      if (line[i] != '\r') clean.push_back(line[i]);
    }
    if (auto t = core::trim(clean); !t.empty()) last = std::string(t);
  }
  if (last.size() > 200) {
    std::size_t n = 197;
    while (n > 0 && (static_cast<unsigned char>(last[n]) & 0xC0) == 0x80) --n;  // not inside a UTF-8 character
    last = last.substr(0, n) + "...";
  }
  return last;
}

std::string RunLauncher::quota_reached(std::string_view error_line) {
  const std::string low = core::to_lower(std::string(error_line));
  static constexpr std::string_view kSigns[] = {"resource_exhausted", "quota",      "rate limit", "rate_limit", "ratelimit",
                                                "too many requests",  "code 429",   "status 429", "error 429",  "usage limit"};
  if (std::none_of(std::begin(kSigns), std::end(kSigns), [&](std::string_view sign) { return low.find(sign) != std::string::npos; })) {
    return {};
  }
  return short_error(error_line);
}

std::int64_t RunLauncher::quota_reset_s(std::string_view text) {
  static const std::regex said(R"((?:resets?|retry|try again)\s+(?:in|after)\s+((?:\d+(?:\.\d+)?\s*[a-z]+[\s,]*)+))", std::regex::icase);
  static const std::regex part(R"((\d+(?:\.\d+)?)\s*([a-z]+))", std::regex::icase);
  std::match_results<std::string_view::const_iterator> m;
  if (!std::regex_search(text.begin(), text.end(), m, said)) return 0;
  const std::string span = m[1].str();
  double total = 0;
  for (auto it = std::sregex_iterator(span.begin(), span.end(), part); it != std::sregex_iterator(); ++it) {
    const double n = std::strtod((*it)[1].str().c_str(), nullptr);
    const auto unit = core::to_lower((*it)[2].str());
    if (unit.starts_with("ms") || unit.starts_with("milli")) total += n / 1000;
    else if (unit.starts_with("d")) total += n * 86400;
    else if (unit.starts_with("h")) total += n * 3600;
    else if (unit.starts_with("m")) total += n * 60;
    else if (unit.starts_with("s")) total += n;
    else break;  // the next word of the sentence
  }
  return static_cast<std::int64_t>(std::ceil(std::min(total, 60.0 * 86400)));
}

std::int64_t RunLauncher::clock_reset_s(std::string_view text, std::int64_t now) {
  static const std::regex said(R"(resets?\s+(?:at\s+)?(?:(jan|feb|mar|apr|may|jun|jul|aug|sep|oct|nov|dec)[a-z]*\.?\s+(\d{1,2}),?\s+(?:at\s+)?)?(\d{1,2})(?::(\d{2}))?\s*(am|pm)?(?![\w:.]))",
                               std::regex::icase);
  std::match_results<std::string_view::const_iterator> m;
  if (!std::regex_search(text.begin(), text.end(), m, said)) return 0;
  const bool minutes = m[4].matched;
  const bool half = m[5].matched;
  if (!minutes && !half) return 0;  // a bare number is no time
  int hour = std::atoi(m[3].str().c_str());
  const int minute = minutes ? std::atoi(m[4].str().c_str()) : 0;
  if (half) {
    if (hour < 1 || hour > 12) return 0;
    hour = hour % 12 + (core::to_lower(m[5].str()) == "pm" ? 12 : 0);
  }
  if (hour > 23 || minute > 59) return 0;
  const auto t = static_cast<std::time_t>(now);
  std::tm at{};
#ifdef _WIN32
  if (::localtime_s(&at, &t) != 0) return 0;
#else
  if (::localtime_r(&t, &at) == nullptr) return 0;
#endif
  at.tm_hour = hour;
  at.tm_min = minute;
  at.tm_sec = 0;
  if (m[1].matched) {
    static constexpr std::string_view kMonths = "janfebmaraprmayjunjulaugsepoctnovdec";
    at.tm_mon = static_cast<int>(kMonths.find(core::to_lower(m[1].str())) / 3);
    at.tm_mday = std::atoi(m[2].str().c_str());
    if (at.tm_mday < 1 || at.tm_mday > 31) return 0;
  }
  auto moment = [&](int days, int years) {
    auto x = at;
    x.tm_mday += days;
    x.tm_year += years;
    x.tm_isdst = -1;
    return static_cast<std::int64_t>(std::mktime(&x));
  };
  auto when = moment(0, 0);
  if (when <= now) when = m[1].matched ? moment(0, 1) : moment(1, 0);
  return when > now ? when - now : 0;
}

std::int64_t RunLauncher::limit_pause_s(std::string_view text, std::int64_t now) {
  const auto in = clock_reset_s(text, now);
  return in > 0 ? std::min<std::int64_t>(in + quota_margin_s, limit_check_s) : limit_retry_s;
}

std::string RunLauncher::network_lost(std::string_view text) {
  static constexpr std::string_view kSigns[] = {"no such host",         "network issue",     "network error",        "network is unreachable",
                                                "connection refused",   "connection reset",  "no route to host",     "could not resolve",
                                                "i/o timeout",          "dial tcp",          "enotfound",            "econnrefused",
                                                "econnreset",           "etimedout",         "eai_again",            "getaddrinfo",
                                                "can't reach the api server"};
  for (const auto& line : core::split(text, '\n')) {
    const std::string low = core::to_lower(line);
    if (std::any_of(std::begin(kSigns), std::end(kSigns), [&](std::string_view sign) { return low.find(sign) != std::string::npos; })) {
      return short_error(error_line(line));
    }
  }
  return {};
}

std::string RunLauncher::short_error(std::string_view error_line) {
  constexpr std::string_view kShort = "\"short_error\":\"";
  if (auto at = error_line.find(kShort); at != std::string_view::npos) {
    std::string out;
    for (std::size_t i = at + kShort.size(); i < error_line.size() && error_line[i] != '"'; ++i) {
      if (error_line[i] == '\\' && i + 1 < error_line.size()) ++i;
      out += error_line[i];
    }
    if (!out.empty()) return out;
  }
  return std::string(error_line);
}

std::string RunLauncher::refusal(const std::string& result_line) {
  auto j = json::parse(result_line, nullptr, false);
  if (!j.is_object()) return {};
  auto str = [&](const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
  auto text = str("result");
  if (str("stop_reason") == "refusal" || text.find("safeguards flagged") != std::string::npos) {
    return text.empty() ? "refusal" : text;
  }
  return {};
}

std::string RunLauncher::stronger_model(const std::string& model) const {
  static const std::vector<std::string> kDefaultOrder = {"cheap", "medium", "strong"};
  const auto& order = cfg_.escalate.empty() ? kDefaultOrder : cfg_.escalate;
  for (std::size_t i = 0; i + 1 < order.size(); ++i) {
    auto it = cfg_.models.find(order[i]);
    if (it == cfg_.models.end() || it->second.model != model) continue;
    for (std::size_t k = i + 1; k < order.size(); ++k) {
      auto up = cfg_.models.find(order[k]);
      if (up != cfg_.models.end() && !up->second.model.empty() && up->second.model != model) return up->second.model;
    }
  }
  return {};
}

std::string RunLauncher::usage_limit(const std::string& result_line) {
  auto j = json::parse(result_line, nullptr, false);
  if (!j.is_object()) return {};
  auto str = [&](const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
  bool error = j.contains("is_error") && j["is_error"].is_boolean() && j["is_error"].get<bool>();
  int status = j.contains("api_error_status") && j["api_error_status"].is_number_integer() ? j["api_error_status"].get<int>() : 0;
  auto text = str("result");
  if (!error) return {};
  if (str("api_error") == "usage_limit_reached" || text.starts_with("You've hit your") ||
      (status == 429 && text.find("limit") != std::string::npos)) {
    return text.empty() ? str("api_error") : text;
  }
  return {};
}

std::optional<double> client_cost(const core::Config& cfg, const std::string& model, const metrics::Tokens& tokens) {
  core::Config priced = cfg;
  if (!priced.prices.contains(model)) {
    auto known = llm::list_price(model);
    if (!known) return std::nullopt;
    priced.prices[model] = *known;
  }
  auto usd = metrics::cost_usd(priced, "mcp", model, tokens);
  return usd ? std::optional<double>(*usd) : std::nullopt;
}

// The session's own result line into costs.jsonl: its tokens, time and turns, and its cost. Claude Code names the cost, at
// list prices; for another client it is worked out from the tokens, and left out when nobody knows the model's price.
void RunLauncher::record_cost(const std::string& run, const Session& s, const std::string& result_line) const {
  auto j = json::parse(result_line, nullptr, false);
  if (!j.is_object()) return;
  const bool claude = s.client.empty() || s.client == "claude";
  const bool named_cost = claude || j.contains("total_cost_usd");  // OpenCode names it too
  std::string model = s.model;
  if (!claude && s.named_model.empty()) {  // not told a model, the client ran its own
    auto own = core::json_str(j, "model");
    if (own.empty()) own = llm::client_model(s.client);
    if (!own.empty()) model = own;
  }
  json row = {{"run", run},
              {"model", model},
              {"duration_ms", count_of(j, "duration_ms") > 0 || s.started == 0 ? count_of(j, "duration_ms") : (core::unix_now() - s.started) * 1000},
              {"num_turns", j.value("num_turns", 0)},
              {"is_error", j.value("is_error", false)},
              {"ts", core::unix_now()}};
  if (j.contains("usage")) row["usage"] = j["usage"];
  if (named_cost) {
    row["cost_usd"] = j.value("total_cost_usd", 0.0);
  } else if (j.contains("usage") && j["usage"].is_object()) {
    metrics::Tokens t;
    t.input = j["usage"].value("input_tokens", std::int64_t{0});
    t.output = j["usage"].value("output_tokens", std::int64_t{0});
    t.cache_read = j["usage"].value("cache_read_input_tokens", std::int64_t{0});
    t.cache_write_5m = j["usage"].value("cache_creation_input_tokens", std::int64_t{0});
    // [prices] may name the client as the list of runs does ("Antigravity"): the line `karkas cost` offers.
    const auto client = llm::mcp_client_name(s.client);
    const bool by_client = s.named_model.empty() && !cfg_.prices.contains(model) && cfg_.prices.contains(client);
    if (auto usd = client_cost(cfg_, by_client ? client : model, t)) row["cost_usd"] = *usd;
  }
  (void)core::append_file(dir_ / "costs.jsonl", row.dump() + "\n");
}

}  // namespace kk::agents
