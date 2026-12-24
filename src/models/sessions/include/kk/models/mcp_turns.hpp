#pragma once
// Agents through MCP, the client's side (docs/adr/0024): what the MCP tools kk_agent_next and
// kk_agent_act show and do. The engine's McpBridgeProvider writes every turn of an agent run to
// the queue (models::McpQueue); the client — Claude Code or its karkas-<tier> subagent — is the
// model of that run: it reads the turn (the same system prompt, tools and messages an API would
// get) and answers with calls of the agent's own tools, which Karkas runs in the agent's sandbox.
#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <vector>
#include <string>

#include "kk/base/error.hpp"
#include "kk/models/mcp_queue.hpp"

namespace kk::models {

class McpTurns {
 public:
  explicit McpTurns(std::filesystem::path project_root);

  // kk_agent_next. list: the turns that wait (who, which subagent), nothing taken. Otherwise the
  // oldest waiting turn — of `run` when given — is taken and shown whole; with `after` (the turn of
  // that run the client answered last) a turn that follows it shows only what is new: the client
  // has the rest already. Waits up to wait_s.
  // seen: the runs this client served already; a new run of the same role leaves out the system prompt
  // and tools it has, and the sections of its first message that did not change (ADR 0026).
  std::string next(const std::string& run, int wait_s, bool list, const std::string& after = {},
                   const std::vector<std::string>& seen = {});
  // kk_agent_act: the answer to `turn` (text and calls [{"name", "input"}]); then the next turn
  // of the same run with only what is new, or how the run ended. Waits up to wait_s.
  Result<std::string> act(const std::string& turn, const std::string& text, const std::string& calls_json, int wait_s);

  // Lines about the tickets this server started (still running or how they ended, with the result
  // of an ended one); set by `karkas mcp`, shown when no turn waits.
  std::function<std::string()> tickets_status;
  // How many tickets or commands this server started still run; -1 when it started none. Set by
  // `karkas mcp`: a list wait ends as soon as they have all ended, not when wait_s runs out (ADR 0029).
  std::function<int()> tickets_running;

  // The first run of `ticket` that waits for its model (who, tier, subagent), waiting up to wait_s; "" when
  // none came. kk_task names it, so the client hands it on without a list (token-cost-notes 3).
  [[nodiscard]] std::string first_run(const std::string& ticket, int wait_s) const;
  // What follows the end of `run` of `ticket`: its next run that waits (to serve only by the subagent it
  // names), or that the ticket has ended — never the ticket's result, which is the main session's to report. A client that serves the
  // assistant's run too goes on with that one (docs/adr/0098).
  [[nodiscard]] std::string after_run(const std::string& ticket, const std::string& run, int wait_s) const;
  void stop() { stopping_.store(true, std::memory_order_relaxed); }

  // The MCP client this server serves ("claude", "agy", ...: `karkas mcp --client`, else the clientInfo of
  // initialize; ADR 0056). A turn meant for another client (a tier bound to it) is left to that client, also when
  // asked for by run. "" = unknown: every turn is served, as before.
  void set_client(std::string id);
  [[nodiscard]] std::string client() const;

 private:
  // The turn may be served by this server: meant for any client, for this one, or this one is unknown.
  [[nodiscard]] bool mine(const McpTurn& t) const;
  [[nodiscard]] bool stopped() const { return stopping_.load(std::memory_order_relaxed); }
  [[nodiscard]] std::string run_end(const std::string& run) const;  // "" while the run goes on
  // The record (JSON text) of the newest seen run of the same role, preferably of the same block.
  [[nodiscard]] std::optional<std::string> seen_like(const McpTurn& t, const std::vector<std::string>& seen) const;
  std::string show(const McpTurn& t, const std::string& request_json, bool whole, const std::vector<std::string>& seen);
  // The turn of another run that `own` waits for, taken and shown; "" when it is gone.
  std::string show_nested(const McpTurn& nested, const McpTurn& own, const std::string& own_turn, const std::vector<std::string>& seen);
  // The words that send the client back to the assistant's run it serves, "" when there is none that goes on.
  [[nodiscard]] std::string back_to_own() const;
  [[nodiscard]] std::string ticket_of_run(const std::string& run) const;  // from its journal
  std::filesystem::path root_;
  McpQueue queue_;
  std::atomic<bool> stopping_{false};
  mutable std::mutex client_mu_;
  std::string client_;
  std::string own_run_, own_turn_;  // of the assistant (docs/adr/0098), with the turn this client answered last
};

// The status of a ticket this server started that has ended (ADR 0029). The first time (reported is
// false) it is the result the client reports from: what each block's agent did, the checks, the api and
// the notes; reported becomes true. After that it is one line: every status of kk_agent_next carries
// it, and repeating each ended ticket's result filled the client's context (bugs.txt 25).
std::string ended_ticket_text(const std::filesystem::path& root, const std::string& id, int exit_code, const std::string& log,
                              bool& reported);

// A turn as the model reads it: whole (system, tools, every message) or only what came after
// the model's last answer (the results of its calls).
std::string format_turn(const McpTurn& t, const std::string& request_json, bool whole);
// The same, leaving out what the client has from `seen_run` (its record of what it was shown).
std::string format_turn(const McpTurn& t, const std::string& request_json, bool whole, const std::string& seen_run_json);

}  // namespace kk::models
