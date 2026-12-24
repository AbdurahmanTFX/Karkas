#pragma once
// Ticket files .karkas/tickets/T-NNNN.ksl (10): append-only except the status line,
// one agent per ticket (lock file), and the "path view" handed to agents (10.1, app. D).
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/model.hpp"

namespace kk::project {

struct Schema;

// The scope of a ticket (docs/adr/0034, 0072): "a.b, c" = these blocks with everything inside them.
std::vector<std::string> scope_blocks(std::string_view scope);
// `block` is one of `blocks` or lies inside one; no blocks = the whole project.
bool in_scope(const std::vector<std::string>& blocks, std::string_view block);
// The scope of a new ticket: known blocks, each once, none that lies inside another one ("" or "root" = the whole
// project = ""); an unknown block is an error.
Result<std::string> checked_scope(std::string_view scope, const Schema& schema);
// The agents a human may name for a request (docs/adr/0072): "worker", "tester", "architect".
bool is_ticket_agent(std::string_view agent);

class TicketStore {
 public:
  explicit TicketStore(std::filesystem::path project_root);

  [[nodiscard]] std::filesystem::path dir() const;
  [[nodiscard]] std::filesystem::path file(std::string_view id) const;

  Result<std::string> next_id() const;
  // kind bug: `text` is the symptom; other kinds: the task. `scope`: a block the human limited
  // the ticket to, or several separated by commas (docs/adr/0034, 0072), "" for the whole project. `agent`: the
  // agent the human named for it ("" = the orchestrator decides).
  Result<Ticket> create(TicketKind kind, std::string_view origin, std::string_view text,
                        const std::vector<std::string>& facts, std::string_view scope = {}, std::string_view agent = {});
  Result<Ticket> load(std::string_view id) const;
  Result<std::vector<Ticket>> list() const;

  // Writes the ticket after checking it only appends to the file on disk:
  // symptom, task and original facts unchanged; old trail and result lines kept as a prefix.
  VoidResult save(const Ticket& t) const;

  // A human's edit of the whole ticket file (karkas-gui; docs/adr/0033): the text must parse as
  // a ticket with the same id; refused while an agent holds the ticket's lock. The append-only
  // rule of save() binds the agents, not the human who owns the ticket. Written canonically.
  Result<Ticket> edit_by_human(std::string_view id, std::string_view text) const;
  // A message of the human about the ticket (the chat in ticket mode, docs/adr/0034): one more
  // original fact "human: <text>", which every agent's path view shows. The caller holds the
  // ticket's lock (the engine before it runs the ticket again).
  VoidResult add_human_fact(std::string_view id, std::string_view text) const;

  // Appends one trail entry plus up to two new facts (10.3).
  VoidResult append(std::string_view id, const TrailEntry& entry, const std::vector<std::string>& new_facts = {}) const;
  // Parses `line` as a trail line ("L1 navigator at=... ", "fact ...", "answer ...").
  VoidResult append_line(std::string_view id, std::string_view line) const;
  VoidResult set_status(std::string_view id, TicketStatus status) const;
  // The agent the human names in a message about the ticket; "" = the orchestrator decides again (docs/adr/0072).
  VoidResult set_agent(std::string_view id, std::string_view agent) const;
  // The graph of tickets (docs/adr/0063): what `id` waits for and the ticket it is part of; every ticket
  // named must exist and the needs may not make a cycle.
  VoidResult set_links(std::string_view id, const std::vector<std::string>& needs, std::string_view parent) const;
  VoidResult add_result(std::string_view id, const std::vector<ResultLine>& lines) const;

  // Exclusive lock .karkas/tickets/T-NNNN.lock (6.4).
  class Lock {
   public:
    Lock() = default;
    explicit Lock(std::filesystem::path p) : path_(std::move(p)) {}
    Lock(Lock&& o) noexcept : path_(std::move(o.path_)) { o.path_.clear(); }
    Lock& operator=(Lock&& o) noexcept;
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    ~Lock();
    [[nodiscard]] bool held() const { return !path_.empty(); }

   private:
    std::filesystem::path path_;
  };
  Result<Lock> lock(std::string_view id, std::string_view owner) const;

 private:
  std::filesystem::path root_;
};

// The path view (10.1): original data + trail entries along root → `at`.
// Entries of other branches are dropped, suspects outside the path are removed,
// and when the view exceeds `token_budget` new facts are folded into
// "+N facts in ticket file" (10.4). `at` = "root" for the orchestrator.
std::string path_view(const Ticket& t, std::string_view at, std::size_t token_budget = 600);

// Next trail level for a block: root = 0, top-level block = 1, ...
int trail_level(std::string_view at);

// --- known failures (docs/adr/0050) -------------------------------------------------------

// The block a free text names: the block whose folder (Block::dir) or listed file (an imported block,
// docs/adr/0009) occurs as a path in the text, also inside a longer one (absolute, "./"), the longest
// match winning; else the longest block id that occurs as a whole word outside a path (the character
// before is not [a-z0-9_./], the one after is not [a-z0-9_]); "" when none.
std::string block_named_in(std::string_view text, const Schema& schema);
// The block a ticket is about: a fact "block <id>" of an existing block; else block_named_in of each
// "found at ..." fact in order, then of the symptom, then of the other facts; "" when none.
std::string ticket_block(const Ticket& t, const Schema& schema);
// Bug tickets whose status is not "closed", by ticket_block; tickets without a block are left out;
// each list in id order.
Result<std::map<std::string, std::vector<Ticket>>> open_bugs(const TicketStore& store, const Schema& schema);
// The sections kk_run_tests adds after its summary: failing blocks with an open bug ticket (a failing
// group uses the tickets of the blocks under it) and those without; "" when nothing fails.
std::string known_failures_text(const std::vector<std::string>& failing,
                                const std::map<std::string, std::vector<Ticket>>& bugs, const Schema& schema);

}  // namespace kk::project

namespace kk::project {

// --- the graph of tickets (docs/adr/0063) ----------------------------------------------------------

struct TicketGraph {
  std::vector<std::string> ready;    // open tickets (not started) whose needs are all closed, by id
  std::vector<std::pair<std::string, std::vector<std::string>>> waiting;  // ticket → the needs not closed yet
  std::vector<std::vector<std::string>> cycles;  // tickets that wait on each other
  std::vector<std::string> critical;  // the longest chain of tickets not closed, first to last
  std::vector<std::vector<std::string>> batches;  // ready tickets that can run at the same time (no shared block)
};
// `schema` (optional) finds the block a ticket without scope is about; a ticket about no block conflicts with all.
TicketGraph ticket_graph(const std::vector<Ticket>& tickets, const Schema* schema);
std::string ticket_graph_text(const TicketGraph& g);
// The needs of `t` that are not closed yet ("" ids skipped).
std::vector<std::string> open_needs(const Ticket& t, const TicketStore& store);

// Runs the ready tickets (docs/adr/0063): the tickets of a batch (no shared block) at the same time, up to
// `parallel`, by `run` (it runs one ticket and returns when it ended); then the graph again, so a ticket
// whose needs just closed runs next. A ticket runs at most once here. Returns each ticket run with its status
// after the run, in the order they ended.
struct ReadyRun {
  std::string id;
  std::string status;
};
std::vector<ReadyRun> run_ready_tickets(const std::filesystem::path& root, const Schema* schema, int parallel,
                                        const std::function<void(const std::string& id)>& run);

}  // namespace kk::project
