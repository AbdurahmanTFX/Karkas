#pragma once
// MCP server over stdio (15): JSON-RPC 2.0, one message per line. stdout carries
// protocol messages only; logs go to stderr / .karkas/karkas.log (6.6).
#include <atomic>
#include <functional>
#include <iosfwd>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::analysis {
class Index;
class ICodeAnalyzer;
}  // namespace kk::analysis

namespace kk::mcp {

struct ServerOptions {
  std::string version = "0.1.0";
  // Only kk_agent_next and kk_agent_act, with short instructions: the server of a headless Claude Code
  // that Karkas starts to serve one run of its agents (`karkas mcp --only-agent`, ADR 0029).
  bool only_agent_tools = false;
  // The tools offered, by name; none: all. An agent that may only ask what the blocks guarantee (`karkas mcp --tools`, ADR 0095).
  std::vector<std::string> only_tools;
  // kk_run_tests(block) → compact result text. Not set → the tool is not offered.
  std::function<std::string(const std::string& block)> run_tests;
  analysis::ICodeAnalyzer* analyzer = nullptr;  // used for index updates before each call
  // Write side, wired by `karkas mcp` (this library does not depend on kk_agents). A tool is
  // offered only when its function is set.
  std::function<std::string()> check;  // kk_check: KSL checks + drift, as `karkas check`
  // kk_done (docs/adr/0123): is the work done? summary: what was done, kept for the next chat when it is; ask: the question to the user
  // the work stops with, then nothing is checked.
  std::function<Result<std::string>(const std::string& summary, const std::string& ask)> done;
  // kk_propose_change: checks a KSL diff and stores it as C-NNNN for the user to approve.
  // `lang`: what a project in `lang auto` gets with it, "" = nothing is said of it.
  std::function<Result<std::string>(const std::string& reason, const std::string& diff, const std::string& lang)> propose_change;
  // Where no change waits for a person what kk_shop took is applied at once (docs/adr/0123): what was done, "" = this one waits.
  std::function<Result<std::string>(const std::string& id)> apply;
  // kk_cut (docs/adr/0124): takes files, folders or functions out of the box of uncut code as a block of their own, and says what crosses its
  // border. Offered where there is such a box.
  std::function<Result<std::string>(const std::vector<std::string>& what, const std::string& id, const std::string& purpose)> cut;
  std::function<void()> before_call;  // before each call of a tool: a client without hooks has its project kept here (docs/adr/0122)
  std::function<Result<std::string>(const std::string& id)> changes;  // kk_changes: "" = list
  // kk_model_for: the model Karkas assigns to work on a block (karkas.toml, ADR 0011/0013) and
  // the Claude Code subagent that runs it. role "" = by the kind of the block.
  std::function<Result<std::string>(const std::string& block, const std::string& role)> model_for;
  // kk_brief / kk_review: the brief for the subagent of a block, and what to check before
  // accepting its work (docs/adr/0018).
  std::function<Result<std::string>(const std::string& role, const std::string& block, const std::string& task)> brief;
  std::function<Result<std::string>(const std::string& block)> review;
  // One line appended to kk_view: the model of the block and its subagent ("" = nothing).
  std::function<std::string(const std::string& block)> model_hint;
  // What the client's chat has used so far, said at the end of a task (kk_now(done), ADR 0088); "" = not known.
  std::function<std::string()> used_so_far;
  // kk_ready: the graph of tickets (docs/adr/0063) — ready tickets, which can run together, who waits for whom.
  std::function<std::string()> ready;
  // kk_pins: the pinned instructions of a block and the nested ones above it (docs/adr/0059); read-only.
  std::function<std::string(const std::string& block)> pins;
  // kk_spec_*: the formulas of the parts (docs/adr/0095), offered when the project has any. mark: `formula` is JSON.
  std::function<Result<std::string>(const std::string& task, int top, const std::string& why)> spec_search;
  std::function<Result<std::string>(const std::string& what)> spec_card;
  std::function<Result<std::string>(const std::string& part, int budget)> spec_slice;
  std::function<Result<std::string>(const std::string& part, const std::string& formula)> spec_mark;
  bool shop = false;  // kk_shop: ready blocks with tested code (docs/adr/0096), for a project that may take them
  std::function<std::string()> library;  // kk_shop, before it looks: brings what is new in the internet, says how the library stands (docs/adr/0118)
  // Agents of the program, started and served from the client (docs/adr/0024).
  // kk_task / kk_debug: a ticket for the same agents as `karkas task` / `karkas debug`; kind
  // "feature" or "bug"; block: limited to that block, or several separated by commas, with what is inside
  // ("" = the whole project, docs/adr/0034); agent: worker | tester | architect, the one the user named
  // (docs/adr/0072). kk_ticket_run: run (or continue) a ticket; note: the user's message about it.
  std::function<Result<std::string>(const std::string& kind, const std::string& text, const std::vector<std::string>& facts,
                                        const std::string& block, const std::string& agent)>
      start_ticket;
  std::function<Result<std::string>(const std::string& id, bool force, const std::string& note, const std::string& agent)> run_ticket;
  // kk_prototype (docs/adr/0035): action "view" | "set" | "send"; for "set" the sketch as JSON
  // {level, idea, blocks: [{name, purpose, kind}], dependencies: [{from, to, note}]}.
  std::function<Result<std::string>(const std::string& action, const std::string& sketch_json)> prototype;
  bool sends_prototype = true;  // false: there is no architect to give it to, only view and set
  // kk_implement: `karkas implement <target>` in the background — its testers and workers wait for
  // the client in mode "mcp", so the client must not run it in its own foreground (it would wait
  // on itself).
  std::function<Result<std::string>(const std::string& target)> implement;
  // kk_agent_next / kk_agent_act: the client is the model of the agents in mode "mcp".
  // after: the turn of `run` the client answered last; the next turn then shows only what is new.
  // seen: runs the client served already; a new run of the same role leaves out what it has (ADR 0026).
  std::function<std::string(const std::string& run, int wait_s, bool list, const std::string& after,
                            const std::vector<std::string>& seen)>
      agent_next;
  std::function<Result<std::string>(const std::string& turn, const std::string& text, const std::string& calls_json, int wait_s)>
      agent_act;
  // Called on initialize with the client's clientInfo.name ("claude-code", "cursor-vscode", ...; "" when it sent
  // none), before the instructions are made: `karkas mcp` learns which client it serves (ADR 0056).
  std::function<void(const std::string& client_name)> on_initialize;
  // The instructions of initialize (they depend on the mode); unset = the default text.
  std::function<std::string()> instructions;
  // Called on EOF before joining in-flight background tool calls so long waits exit promptly.
  std::function<void()> on_stop;
};

class Server {
 public:
  Server(analysis::Index& idx, ServerOptions opts);

  // Handles one JSON-RPC message; returns the response line, or nullopt for notifications.
  std::optional<std::string> handle(std::string_view line);
  // Reads messages from `in` until EOF; returns the process exit code.
  int serve(std::istream& in, std::ostream& out);

  static const std::vector<std::string>& supported_versions();  // newest first
  // tools/list payload (JSON text) — also used for documentation.
  [[nodiscard]] std::string tools_json() const;

 private:
  analysis::Index& idx_;
  ServerOptions opts_;
  std::atomic<bool> initialized_{false};
  mutable std::mutex idx_mu_;
};

}  // namespace kk::mcp
