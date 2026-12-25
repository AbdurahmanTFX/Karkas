#pragma once
// The scenarios of section 13 on top of the agent loop: design top-down with stops for
// approval, implement leaves (testers, workers, composition root, integration tests),
// tasks and debugging by descending the schema with append-only tickets (10, 11, 12). The steps are in the headers it
// forwards to; a program outside the engine needs only this one (docs/adr/0094).
#include <memory>
#include <string>
#include <vector>

#include "kk/agents/advice.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/finding_options.hpp"
#include "kk/agents/marking_options.hpp"
#include "kk/agents/proving_options.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/config.hpp"

namespace kk::shop {
struct Catalogue;
struct Wanted;
}  // namespace kk::shop

namespace kk::agents {

struct Sketch;
struct TalkOptions;

class Engine {
 public:
  // Opens the project index; fails without throwing (6.6).
  static Result<std::unique_ptr<Engine>> create(fs::path root, project::Config cfg, EngineOptions opts = {});
  ~Engine();
  Engine(const Engine&) = delete;
  Engine& operator=(const Engine&) = delete;

  [[nodiscard]] const project::Config& config() const;

  // --- 13.1 new project -------------------------------------------------------------------
  // sketch: the human's prototype of the level (docs/adr/0035): the architect keeps its blocks and
  // dependencies (checked by the program) and offers better variants of critical places as changes.
  Result<std::string> design(const std::string& idea, const Sketch* sketch = nullptr);
  Result<std::string> expand(const std::string& block, bool all, const Sketch* sketch = nullptr);
  // what: "L0", "api" (optionally one block), or a change id C-NNNN.
  Result<std::string> approve(const std::string& what, const std::string& block = "");
  Result<std::string> reject(const std::string& change_id);
  Result<std::string> implement(const std::string& target);

  // karkas adapt (docs/adr/0061): the architect makes an imported schema meaningful, group by group, top down —
  // purposes, names, sub-groups and moves as an edit script, guarantees as proposed changes. scope: a group,
  // or "root" / "all" for the whole project. direct: one answer per group from its context, no reading of code.
  // apply: each group's edit script is applied before the groups inside it are adapted; otherwise the scripts are
  // written to .karkas/adapt/ for `karkas edit batch`.
  Result<std::string> adapt(const std::string& scope, bool direct, bool apply);
  // The groups adapt would visit and the estimated input tokens of their first requests.
  Result<std::string> adapt_estimate(const std::string& scope, bool direct);

  // karkas spec mark (docs/adr/0095): the formulas of the parts from a model, checked by the program; and what it would take.
  Result<std::string> mark(const MarkingOptions& o);
  Result<std::string> mark_estimate(const MarkingOptions& o);
  // karkas spec lessons (docs/adr/0097): the formulas there are as questions with their answers, for a model of one's own.
  Result<std::string> lessons(const LessonOptions& o);
  // karkas spec find (docs/adr/0095): a request in anybody's words, the parts whose guarantees answer it.
  Result<std::string> find(const FindingOptions& o);
  Result<Found> look(const FindingOptions& o);  // the same, its parts apart: the formula, the causes, what it took
  // karkas spec link (docs/adr/0095): which guarantees the tests check, from a model, checked by the program; and what it would
  // take. karkas spec prove: tests for the guarantees of a block that have none.
  Result<std::string> link(const ProvingOptions& o);
  Result<std::string> link_estimate(const ProvingOptions& o);
  Result<std::string> prove(const std::string& block);
  // karkas shop ask (docs/adr/0103): a model names the ready blocks that do what is described. language: of its words, "Russian"; "" = that
  // of the description.
  Result<Advised> advise(const shop::Catalogue& c, const shop::Wanted& wanted, const std::string& language = {});

  // --- 13.2 / 13.3 tickets -------------------------------------------------------------------
  // scope: the block the human limited the request to, or several separated by commas (docs/adr/0034, 0072):
  // the descent starts at a single one (no orchestrator decision for the first step), the orchestrator picks
  // only among them and inside them, and no change may touch another card.
  // agent: the one the human named ("worker", "tester", "architect"): the orchestrator picks the block, that
  // agent takes the request there (docs/adr/0072).
  Result<std::string> task(const std::string& description, const std::string& scope = "", const std::string& agent = "");
  Result<std::string> debug(const std::string& symptom, const std::vector<std::string>& facts,
                                const std::string& origin = "human", const std::string& scope = "", const std::string& agent = "");
  // force: run even when the last run stopped on something only a human resolves and
  // nothing changed since (otherwise refused without starting a model, ADR 0020).
  // note: a message of the human about the ticket, added as a fact "human: ..." before the run;
  // the run is then forced (the human gave something new) and a closed ticket reopens.
  // agent: the one this message is for; a message without one goes the usual way again.
  Result<std::string> run_ticket(const std::string& id, bool force = false, const std::string& note = "",
                                     const std::string& agent = "");
  // Notes projects (docs/adr/0039): the assistant reads the notes, answers the request and proposes
  // edits as N-NNNN (applied at once with auto_approve). `scope`: the note or topic it is about.
  Result<std::string> notes(const std::string& request, const std::string& scope = "");
  // The assistant of the chat (docs/adr/0098, kk/agents/talk.hpp): it answers, or has the steps above done and tells what came of them.
  Result<std::string> talk(const TalkOptions& options);
  // ask(block, question): short cheap agent; the answer is appended to the trail (10.5).
  Result<std::string> ask(const std::string& block, const std::string& question, const std::string& ticket);

  // --- leaves (stage 6) ----------------------------------------------------------------------
  LeafOutcome run_tester(const std::string& block, const std::string& ticket = "");
  LeafOutcome run_worker(const std::string& block, const std::string& ticket, const std::string& task,
                         const std::string& difficulty = "");
  Result<build::TestRun> test(const std::string& block);

  // Context texts (exposed for tests: the orchestrator never sees code).
  // task: what the agent is asked; a worker of an imported block then gets the declarations of the
  // linked headers that the functions the task names use (ADR 0029).
  std::string context_for(Role role, const std::string& block, const std::string& task = {});

 private:
  explicit Engine(std::unique_ptr<Desk> desk);
  std::unique_ptr<Desk> desk_;
};

}  // namespace kk::agents
