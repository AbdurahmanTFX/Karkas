#pragma once
// Mode mcp without a client session (docs/adr/0029). Karkas serves the turns of its agents itself: for
// every run whose turn has waited untaken for a few seconds, it starts a headless client that serves
// that run alone — Claude Code (`claude -p` on the claude.ai login: no API key reaches it) with the model
// of the run's tier, a short system prompt and only kk_agent_next / kk_agent_act, or another client of
// the project (docs/adr/0076) — in a working folder outside the project (no CLAUDE.md or AGENTS.md, no
// files of the project to edit, no memory of other sessions), and it ends when the run ends. A nested run
// (an ask of the orchestrator) gets a session of its own tier, not the parent's (a cheap ask at Opus
// prices). Each session's stream goes to .karkas/mcp/launch/<run>.jsonl, its cost to costs.jsonl there.
#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "kk/core/config.hpp"
#include "kk/llm/mcp_bridge.hpp"
#include "kk/metrics/metrics.hpp"

namespace kk::agents {

// The money of tokens a client spent on `model`: at the price [prices] names for it, else at the vendor's list price
// (llm::list_price). nullopt when neither knows the model (docs/adr/0090).
std::optional<double> client_cost(const core::Config& cfg, const std::string& model, const metrics::Tokens& tokens);

class RunLauncher {
 public:
  // `ask`: no client starts by itself here; one starts once the user allowed it after this launcher was made
  // (McpQueue::allow_client, docs/adr/0075). `ready`: for launch "auto" the clients that start here
  // (llm::launch_clients; looked for on this machine when not given, docs/adr/0076).
  RunLauncher(std::filesystem::path root, core::Config cfg, bool ask = false,
              std::optional<std::vector<std::string>> ready = std::nullopt);
  ~RunLauncher();
  RunLauncher(const RunLauncher&) = delete;
  RunLauncher& operator=(const RunLauncher&) = delete;

  void start();  // the watcher thread
  void stop();   // stops watching, gives the sessions a moment to end with their runs, then ends them
  // Waits until no session it started is running (its result and cost are in costs.jsonl), at most `timeout_s`;
  // true when none runs. The ticket's cost is read after it (docs/adr/0031).
  bool settle(int timeout_s);

  // The command line of the session that serves the run of `t` (with `model` in place of the turn's); empty when no
  // client of this launcher serves it.
  [[nodiscard]] std::vector<std::string> command_for(const llm::McpTurn& t, const std::string& model = {}) const;
  // The client whose session serves the run of `t`: the one [agents] launch names, "custom", or for launch "auto" the
  // turn's own client among the project's clients that start here (llm::launch_client_for, ADR 0076); "" = none.
  [[nodiscard]] std::string client_for(const llm::McpTurn& t) const;
  // The folder the sessions start in, outside the project: Gemini CLI, Qwen Code and OpenCode find their karkas
  // server there (.gemini/settings.json, .qwen/settings.json, opencode.json), one that serves only the agents' turns.
  [[nodiscard]] const std::filesystem::path& workdir() const { return work_; }
  // The environment of a session: this one without ANTHROPIC_API_KEY / ANTHROPIC_AUTH_TOKEN (the
  // claude.ai login, never an API key), with long MCP timeouts (a build can take minutes).
  // With `cwd`, PWD names that folder (OpenCode takes its project from PWD, not from the folder it runs in). With
  // `program_dir`, PATH begins with that folder: a client found outside PATH finds its node there (docs/adr/0084).
  [[nodiscard]] static std::vector<std::string> session_environment(const std::filesystem::path& cwd = {},
                                                                    const std::filesystem::path& program_dir = {});
  // The runs this launcher started a session for.
  [[nodiscard]] std::vector<std::string> launched() const;
  // A run served by a launched session: an MCP client leaves its turns alone, and a second launcher
  // (the GUI's engine next to a terminal's) does not start another session for it.
  static std::filesystem::path marker(const std::filesystem::path& root, const std::string& run);

  static constexpr int kGraceS = 3;  // a parent run's session takes a nested run's turn within this
  // A session that runs this long without taking its turn is said once (a login window, a question nobody sees).
  static inline int slow_start_s = 120;
  // A session that ends on the claude.ai usage limit ("You've hit your 5-hour limit · resets 11:50pm"):
  // no session starts for this long, then one tries again; the turns wait without timing out
  // (McpQueue::pause_until) and the try does not count. Endless Sky's C3 run 4 ran into the limit: two
  // failed starts, a 30-minute wait, a failed run, and its worker went a tier up.
  static inline int limit_retry_s = 300;
  // A session that ends because its client has no connection: another one starts after this long, so many times in a
  // row, before the run stops and says it (a Wi-Fi that was away for a minute; docs/adr/0084).
  static inline int network_wait_s = 20;
  static inline int network_tries = 6;
  // The text of a session's result line when it ended on the usage limit, empty otherwise.
  [[nodiscard]] static std::string usage_limit(const std::string& result_line);
  // The text of a session's result line when the model's safeguards refused the turn ("Sonnet 5.5's
  // safeguards flagged this message ... change your model"), empty otherwise. The run then goes on at
  // once with the next tier's model (Endless Sky's C3 run 5: Sonnet refused a fix worker's turn twice,
  // Opus served it); the try does not count.
  [[nodiscard]] static std::string refusal(const std::string& result_line);
  // Why a session failed, from what it wrote to stderr: its last line that is not empty, without terminal colours,
  // at most 200 characters ("" when it wrote nothing). OpenCode on a model that is gone: "Error: Model ... deprecated."
  [[nodiscard]] static std::string error_line(std::string_view text);
  // The error of a session that ended on the limit of its client's subscription or API ("RESOURCE_EXHAUSTED (code
  // 429): Individual quota reached ... Resets in 2h1m39s", "429 Too Many Requests", "rate limit"), from its error
  // line: the client's own short text when it gives one, "" for any other failure (ADR 0083).
  [[nodiscard]] static std::string quota_reached(std::string_view error_line);
  // In how many seconds that limit resets, as its text says ("Resets in 2h1m39s", "try again in 20s"); 0 = not said.
  [[nodiscard]] static std::int64_t quota_reset_s(std::string_view text);
  // The same for a text that names the time of the day, as Claude Code does ("resets 8:20pm (Asia/Bishkek)", "resets Dec
  // 21, 9am"), from `now` (unix seconds) by the clock of this computer, whose zone Claude Code names; 0 = not said.
  [[nodiscard]] static std::int64_t clock_reset_s(std::string_view text, std::int64_t now);
  // How long no Claude session starts after its limit `text`: until it resets (quota_margin_s later), but a far reset is
  // looked at again every limit_check_s (a bigger plan ends the limit early); limit_retry_s when the text names no time.
  [[nodiscard]] static std::int64_t limit_pause_s(std::string_view text, std::int64_t now);
  static inline int limit_check_s = 1800;
  // A limit that resets within this time is waited for, the run goes on by itself then (quota_margin_s later: the
  // clocks differ); a later one stops the run, and no session of the client starts before it (docs/adr/0085).
  static inline int quota_wait_max_s = 6 * 3600;
  static inline int quota_margin_s = 20;
  // The line of a session's stderr that says its client has no connection ("no such host", "ECONNREFUSED", "network
  // issue"), "" when none does.
  [[nodiscard]] static std::string network_lost(std::string_view text);
  // The same in the result line of a Claude Code session, which says it there and nothing on stderr ("API Error: Can't reach the
  // API server ... (EAI_AGAIN)", docs/adr/0086); "" for every other end.
  [[nodiscard]] static std::string connection_failed(const std::string& result_line);
  // What a result line of Claude Code says at its end: of an error the first line (its last one is "Message ID: ..."), of an
  // answer the last one; "" when the line is none.
  [[nodiscard]] static std::string answer_of(const std::string& result_line);
  // What a client's headless session wrote to its stdout, as a result line of Claude Code ("type":"result"): its last words, its
  // tokens, its model and cost when it names them. Claude Code's own line as it is; Antigravity, Gemini CLI, Qwen Code,
  // Codex and OpenCode in their JSON formats; "" when it reported nothing (docs/adr/0090, 0091).
  [[nodiscard]] static std::string session_result(const std::string& output);
  // The client's own short text of an error line with JSON ("short_error":"..."), else the whole line.
  [[nodiscard]] static std::string short_error(std::string_view error_line);
  // The model of the tier above the one whose model is `model` ("" when it is the strongest or unknown).
  [[nodiscard]] std::string stronger_model(const std::string& model) const;

 private:
  struct Session {
    int pid = 0;
    std::string model;           // the model of its last start
    std::string named_model;     // the model its command line named ("": the client ran the one it is set to)
    std::string client;          // the client it is ("claude", "agy", ... or "custom")
    std::string model_override;  // after a refusal: the stronger model the run goes on with
    int launches = 0;
    bool running = false;
    std::uintmax_t log_from = 0;  // where its stream starts in the run's log: the tries of a run share one file
    std::uintmax_t err_from = 0;  // the same in the run's .err
    std::shared_ptr<void> process;  // Windows: the core::win::Child of the session (docs/adr/0046)
    std::string turn;            // the turn its last start was for: still waiting after two starts = nobody serves it
    std::string last_words;      // why the last one ended, for the ticket (its error, or the last line of its answer)
    std::int64_t started = 0;
    bool told_slow = false;      // slow_start_s was said
    int network_fails = 0;       // sessions in a row that ended without a connection
    std::string network_words;   // what the first of them said
    std::int64_t not_before = 0;  // no session starts before this
  };
  void watch();
  void launch(const llm::McpTurn& t);
  void reap();
  void give_up(const std::string& run, const Session& s);
  void record_cost(const std::string& run, const Session& s, const std::string& result_line) const;
  // The result line of the session that started at `from` in the run's log ("" when it wrote none: an earlier try's
  // line, a usage limit or a refusal, is not taken for its own).
  [[nodiscard]] std::string result_line(const std::string& run, std::uintmax_t from = 0) const;
  // The last line of what that session answered: the text of its result line, or of its output ("" = nothing).
  [[nodiscard]] std::string answer_line(const std::string& run, std::uintmax_t from = 0) const;

  std::filesystem::path root_;
  core::Config cfg_;
  llm::McpQueue queue_;
  bool ask_ = false;
  std::int64_t made_at_ = 0;
  std::filesystem::path dir_;   // <project>/.karkas/mcp/launch
  std::filesystem::path work_;  // the sessions' working folder, outside the project
  std::string cli_;             // the karkas whose `mcp --only-agent` serves the sessions
  std::vector<std::string> ready_;  // launch "auto": the clients that start here (llm::launch_clients)
  std::atomic<bool> stop_{false};
  std::thread thread_;
  mutable std::mutex mu_;
  std::map<std::string, Session> sessions_;  // by run
  std::set<std::string> told_;  // the runs said to wait for a client that does not start here, or for its quota
};

}  // namespace kk::agents
