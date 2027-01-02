#pragma once
// One run of a ticket down the schema (10, 11): the state of its descent and a method per step of it. run() is the whole
// story; its chapters are in ticket_run.cpp (the loop, the end of a run), ticket_decide.cpp (orchestrator and navigator),
// ticket_leaf.cpp (a block's worker and the check of its work), ticket_tests.cpp (the testers), ticket_break.cpp (who tries to
// break the repair of a bug), ticket_build.cpp (the project as a whole), ticket_changes.cpp (cards that change on the way),
// ticket_plan.cpp (several blocks) (docs/adr/0094).
#include <cstdint>
#include <deque>
#include <map>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/leaf_tools.hpp"
#include "kk/agents/whole.hpp"
#include "kk/base/error.hpp"
#include "kk/build/repair.hpp"
#include "kk/build/testing.hpp"
#include "kk/models/tokens.hpp"
#include "kk/project/folders.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "repair_record.hpp"

namespace kk::agents {

// The plan of a feature (ADR 0026): the blocks the orchestrator listed in `next`, sent one after
// another without asking it again; it hears of the ticket only when a block does not end done.
struct TicketPlan {
  struct Step {
    std::string block, difficulty, why;
  };
  std::deque<Step> steps;  // not sent yet
  bool going = false;
  int no = 0, total = 0;
  std::string why;  // what the block sent last is to do
};
std::deque<TicketPlan::Step> read_plan(const nlohmann::json& in);
std::string plan_text(const std::deque<TicketPlan::Step>& steps);

// What the files of a block hold (path -> hash; "-" when missing): the files of its card for an imported block,
// the files of its folder but its card otherwise. A worker's done with none of them changed did nothing
// (docs/adr/0031, bugs.txt 14).
std::map<std::string, std::string> block_files_state(const fs::path& root, const project::Schema& s, const project::Block& b);

// What an agent leaves to do in these blocks (none = in any), a line for each.
std::string left_in(const LeafOutcome& lo, const std::vector<std::string>& blocks);

class TicketRun {
 public:
  // `cards`: the schema the run starts with, without errors; `force`: the human runs it again on purpose.
  TicketRun(Desk& desk, const project::Ticket& t, project::Schema cards, bool force);
  // Runs the ticket to its end: its text, or why there is none.
  Result<std::string> run();

 private:
  using Text = Result<std::string>;
  using Ended = std::optional<Text>;  // the run is over with this text; nothing: it goes on

  // What a step says: the visit goes on with its next step, the next visit comes (of another block, or of the same one
  // again), or the run is over.
  class Step {
   public:
    Step(Text t) : kind_(Kind::End), text_(std::move(t)) {}
    Step(std::string t) : Step(Text(std::move(t))) {}
    static Step next() { return Step(Kind::Next); }
    static Step visit() { return Step(Kind::Visit); }
    [[nodiscard]] bool goes_on() const { return kind_ == Kind::Next; }
    [[nodiscard]] bool ends() const { return kind_ == Kind::End; }
    Text& text() { return text_; }

   private:
    enum class Kind { Next, Visit, End };
    explicit Step(Kind k) : kind_(k) {}
    Kind kind_;
    Text text_;
  };

  // One look at the ticket at its place: the cards and the ticket as they are now, and the block (none: the root).
  struct Visit {
    const project::Schema* s;
    const project::Ticket* ticket;
    const project::Block* b;
  };
  // What the worker of the block did, and what the check of it says so far.
  struct Work {
    Visit at;
    LeafOutcome lo;
    std::map<std::string, std::string> files_before;  // the state of the block's files when the worker began
    build::RegressionPlan regression;
    Result<build::TestRun> tr;
    std::string verify;
    bool green = false;
    std::set<std::string> broke;  // what its work broke elsewhere, to settle before the ticket closes
    std::string inv_line;         // what the testers added
  };

  // --- the loop and the end (ticket_run.cpp)
  Step visit(const Visit& at);
  std::string cost_line();
  std::string finish(project::TicketStatus st, std::vector<project::ResultLine> lines);
  Text stopped(const std::string& role, const std::string& at);
  void answer_fact(const std::string& block, const std::string& status, const std::string& text);
  void part_done(const std::string& what, const std::string& files);
  void spend(const models::Tokens& tokens, double usd);
  std::set<std::string> changed_blocks() const { return {done_blocks_.begin(), done_blocks_.end()}; }
  [[nodiscard]] static std::string request_of(const project::Ticket& t) { return t.task.set ? t.task.value : t.symptom.value; }
  // The word before the verdict of a run that is not good: one that did not end has neither passed nor failed (docs/adr/0100).
  [[nodiscard]] static std::string bad_run(const Result<build::TestRun>& run) { return run && !run->cut.empty() ? "NOT CHECKED " : "REGRESSION "; }

  // --- who decides (ticket_decide.cpp)
  Step decide(const Visit& at);
  std::string decision_words(const Visit& at, bool orch);
  std::string since_last_result(const project::Ticket& ticket);
  std::string agreed_scope();
  std::string news_for_orchestrator();
  std::string named_agent_words() const;
  std::string likely_blocks(const Visit& at);
  std::string by_guarantees(const project::Ticket& ticket);
  std::string unfit(const std::string& block);
  Step dispatched(nlohmann::json& in, const std::string& role, int level);
  Step change_proposed(const Visit& at, const nlohmann::json& in, bool weaker_orchestrator);
  bool leaves_find_gaps(const Visit& at, const project::Change& c);
  Step closed_by_orchestrator(const nlohmann::json& in);
  Step not_in_group(const Visit& at, const nlohmann::json& in, int level);
  Step named_agent(const Visit& at);

  // --- one block's work (ticket_leaf.cpp)
  Step work(const Visit& at);
  std::pair<std::string, std::string> worker_task(const Visit& at);  // the task and the tier it needs ("" = routing decides)
  bool changed_nothing(const Work& w);
  Step check_work(Work& w);
  void add_new_files(Work& w);
  void build_and_test(Work& w);
  Result<build::TestRun> tests_of(const std::vector<std::string>& blocks);
  Step full_build_failed(const Work& w);
  void write_history(const Work& w);
  Step part_of_feature_done(const Work& w);
  Step work_ends(const Work& w);
  Step not_here_answer(const Work& w);
  Step contract_change(const Work& w);

  // --- testers (ticket_tests.cpp)
  Step stale_test_stops_worker(Work& w);
  Step stale_tests_fail(Work& w);
  Step test_new_invariants(Work& w);
  Step test_behavior(Work& w);
  Step correct_behavior_test(const Work& w);
  Step correct_contract_test(const Work& w);
  void blames_behavior_test(LeafOutcome& lo);
  std::vector<std::string> in_test_dir(const std::string& files) const;

  // --- who tries to break the repair of a bug (ticket_break.cpp, docs/adr/0100)
  // What the tests say after a look at the repair.
  struct After {
    build::TestRun run;
    std::string error;               // they could not run
    std::vector<std::string> fails;  // and did not before the ticket
    std::string block;               // whose they are
    bool unbuilt = false;            // the new tests do not build
  };
  void keep_as_they_are(const std::vector<std::string>& blocks);
  void written_by(const std::string& tier);
  Ended go_on_at_the_try();
  Step try_to_break(std::vector<project::ResultLine>& lines);
  [[nodiscard]] std::vector<RepairRecord::Change> untried(const project::Schema& s) const;
  [[nodiscard]] RepairLook look_at(const project::Schema& s, const std::vector<RepairRecord::Change>& changes, const std::vector<project::ResultLine>& lines) const;
  LeafOutcome have_a_look(const RepairLook& look, const std::string& at);
  After tests_after(const project::Schema& s, const std::vector<std::string>& blocks);
  [[nodiscard]] std::string how_it_broke(const std::string& block, const LeafOutcome& lo, const std::vector<std::string>& fails) const;
  Step broke(const std::string& block, const std::string& how, const RepairLook& look, const LeafOutcome& lo, const std::vector<project::ResultLine>& lines);
  Step not_over(const std::string& block, const std::string& how, const std::string& what, const std::vector<project::ResultLine>& lines);
  Step not_whole(const std::string& block, const std::string& rest, const std::vector<project::ResultLine>& lines);
  Step still_broken(const Work& w);
  Step test_in_doubt(const std::string& who, const LeafOutcome& lo);
  Step nobody_tried(std::vector<project::ResultLine> lines, const std::string& why);
  void note_bug(const std::string& block, const std::string& what);
  void list_tests(bool more_come) const;
  [[nodiscard]] std::set<fs::path> test_folders(const project::Schema& s, const std::vector<std::string>& blocks) const;
  [[nodiscard]] std::string stronger_author(const std::string& block) const;
  void leave_out_own_tests(build::TestRun& run) const;

  // --- the project as a whole (ticket_build.cpp)
  Ended check_before();
  Ended build_asked();
  Ended build_in_the_way(const project::Schema& s);
  Ended repair(Verdict& v, bool build_ticket, const std::string& why);
  Step close(std::vector<project::ResultLine> lines, bool build_ticket = false);
  Ended check_whole(std::vector<project::ResultLine>& lines, std::vector<project::ResultLine>& checked, bool build_ticket);
  Ended by_one(const std::vector<std::string>& blocks, std::string tier, const std::string& plan_words);
  Step plan_by_one(const project::Schema& s);

  // What is said to an agent or the human, with the folders of a block as this project calls them.
  [[nodiscard]] std::string own(std::string_view said) const { return project::in_own_folders(said, cards_.project.dirs); }

  // --- cards that change on the way, and what blocks ask of each other (ticket_changes.cpp)
  std::string outside_limit(const std::string& diff) const;
  Result<project::Change> propose(const std::string& who, const std::string& reason, const std::string& diff);
  std::string wait_for_change(const Result<project::Change>& c, const std::string& cause, const std::string& not_applicable);
  void card_changed(const std::string& change, const std::string& by);
  bool auto_approve(const std::string& change);
  LeafToolHost::ApproveNow approve_now(const std::string& block);
  std::string card_approved(const std::string& block, const std::string& change, const std::string& approval);
  void ask_block(const std::string& block, const std::string& what, const std::string& by);
  std::string asked_text(const std::string& sep) const;
  void ask_skeletons();

  // --- several blocks (ticket_plan.cpp)
  [[nodiscard]] fs::path plan_file() const;
  void go_on_with_plan();
  void start_step();
  std::deque<TicketPlan::Step> in_order(std::deque<TicketPlan::Step> steps);
  std::vector<std::string> scope_not_done();
  Ended after_done();

  static constexpr int kMaxVisits = 30;
  static constexpr int kMaxRootVisits = 8;   // orchestrator decisions in one run (leaves of a feature + bounces)
  static constexpr int kMaxLeavesDone = 10;  // leaves of one feature in one run (a plan has up to 9)
  static constexpr int kLikelyBlocks = 8;    // candidates the code index gives the orchestrator (ADR 0028)
  static constexpr int kMaxRepairs = 4;
  static constexpr int kMaxBreaks = 3;       // a repair that was broken more often goes to a human (docs/adr/0100)

  // --- the ticket
  Desk& desk_;
  const std::string id_;
  const project::Schema cards_;  // as the run found them
  const bool force_;
  const bool bug_;
  const std::string request_;
  const bool fresh_;  // no agent has looked at it yet
  const std::vector<std::string> begin_;  // the blocks of its scope: where the work begins
  const std::vector<std::string> limit_;  // the blocks the human limited it to (docs/adr/0034, 0072): the descent stays inside
  const std::string limit_text_;
  const std::string agent_;  // the one the human named (docs/adr/0072): the orchestrator picks the block, it takes the request there
  const bool testers_;       // a tester switched off writes no new test; one the human named still runs (docs/adr/0093)
  const bool whole_;         // the program builds and checks the project itself: no imported blocks, code may change
  const fs::path ticket_tests_;  // the behaviour tests of this ticket for the project's test command (ADR 0029)
  const std::int64_t started_;   // the runs of this ticket from now on (its cost line)

  // --- where it is
  std::string current_ = "root";
  std::string difficulty_;
  TicketPlan plan_;
  std::map<std::string, int> not_here_;          // scope → count of children that said not_here
  std::map<std::string, std::string> answered_;  // block → what it answered in this run (not sent again)
  std::vector<project::ResultLine> done_lines_;     // leaves finished in this run (a feature over blocks)
  std::vector<std::string> done_blocks_;
  std::set<std::string> inv_tested_;           // leaves whose new invariants went to the tester in this run
  std::map<std::string, std::string> retask_;  // leaf → what its next worker run must do first
  std::map<std::string, std::string> found_;   // block → what the search by guarantees tells its worker (docs/adr/0095)
  models::Tokens total_;
  double cost_ = 0;

  // What the blocks done in this run say others still need (docs/adr/0086): the ticket does not close on its plan while
  // something is asked, the orchestrator decides with it, and the worker of the block reads it.
  std::map<std::string, std::vector<std::string>> asked_;  // block → "what (asked by whom)"
  std::map<std::string, int> sent_again_;                  // block → how often an ask made it free for one more send
  std::set<std::string> skeletons_said_;

  // The project before the first agent (docs/adr/0085).
  build::Baseline before_;
  build::TestRun first_;                             // the check it comes from
  std::vector<std::string> missing_headers_;  // the program could not write them from the card
  std::set<std::string> api_changed_;         // by the repair agent
  int repairs_ = 0;                           // sessions of the repair agent in this run
  bool one_tried_ = false;                    // one agent for all blocks of the ticket had its turn (docs/adr/0092)

  // The behaviour test of an imported feature (ADR 0029).
  struct {
    bool tested = false;
    std::string failure;   // for the orchestrator's next decision
    std::string retask;    // and for the worker it sends to fix it
    int fixes = 0;         // sends left to fix it, each a tier higher
    bool fix_now = false;  // the worker of this step fixes it
    std::string passed;    // the fix made the test pass: said to the orchestrator once
  } behavior_;
  std::set<std::string> stale_tests_seen_;  // blocks after which the tester looked at tests that belong to no block

  // Full builds of an imported project.
  struct {
    std::map<std::string, int> sent;  // how often a block got its errors as a task (ADR 0028)
    int asked = 0;                    // and the orchestrator those that name no block
    std::string failure;  // no error of it names a block's file: for the orchestrator (ADR 0030)
    std::string retask;   // and for the worker it sends next
  } full_build_;

  // The repair of a bug and who tried to break it (docs/adr/0100).
  RepairRecord record_;
  struct {
    int looks = 0;
    int breaks = 0;
    bool unchecked = false;  // nobody ran the tests since the repair was written
    bool off_said = false;   // the ticket says that the tester is switched off
  } tries_;

  struct {
    int visits = 0;
    bool escalate = false;  // a decision came back: the next ones are a tier higher (ADR 0029)
    bool escalation_said = false;
    bool reviewed = false;  // one review of its change by its leaves per run
    std::string gaps;       // what they found, for its next decision
    bool linted = false;    // one check of its change for fns named only in notes (ADR 0029)
  } orchestrator_;
  int auto_approved_ = 0;
};

}  // namespace kk::agents
