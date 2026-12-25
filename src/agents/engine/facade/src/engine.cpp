#include "kk/agents/engine.hpp"

#include <fmt/format.h>
#include <utility>

#include "kk/agents/adapt.hpp"
#include "kk/agents/approve.hpp"
#include "kk/agents/ask.hpp"
#include "kk/agents/context.hpp"
#include "kk/agents/design.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/implement.hpp"
#include "kk/agents/finding.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/librarian.hpp"
#include "kk/agents/marking.hpp"
#include "kk/agents/proving.hpp"
#include "kk/agents/talk.hpp"
#include "kk/agents/tester.hpp"
#include "kk/agents/ticket.hpp"
#include "kk/agents/types.hpp"
#include "kk/agents/worker.hpp"
#include "kk/base/error.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/config.hpp"

namespace kk::agents {

Result<std::unique_ptr<Engine>> Engine::create(fs::path root, project::Config cfg, EngineOptions opts) {
  auto desk = Desk::open(std::move(root), std::move(cfg), std::move(opts));
  if (!desk) return std::unexpected(desk.error());
  return std::unique_ptr<Engine>(new Engine(std::move(*desk)));
}

Engine::Engine(std::unique_ptr<Desk> desk) : desk_(std::move(desk)) {}
Engine::~Engine() = default;

const project::Config& Engine::config() const { return desk_->cfg; }

Result<std::string> Engine::design(const std::string& idea, const Sketch* sketch) { return agents::design(*desk_, idea, sketch); }
Result<std::string> Engine::expand(const std::string& block, bool all, const Sketch* sketch) {
  return agents::expand(*desk_, block, all, sketch);
}
Result<std::string> Engine::approve(const std::string& what, const std::string& block) { return agents::approve(*desk_, what, block); }
Result<std::string> Engine::reject(const std::string& change_id) { return agents::reject(*desk_, change_id); }
Result<std::string> Engine::implement(const std::string& target) { return agents::implement(*desk_, target); }
Result<std::string> Engine::adapt(const std::string& scope, bool direct, bool apply) { return agents::adapt(*desk_, scope, direct, apply); }
Result<std::string> Engine::adapt_estimate(const std::string& scope, bool direct) { return agents::adapt_estimate(*desk_, scope, direct); }

Result<std::string> Engine::mark(const MarkingOptions& o) {
  auto m = agents::mark(*desk_, o);
  if (!m) return std::unexpected(m.error());
  return std::move(m->text);
}
Result<std::string> Engine::mark_estimate(const MarkingOptions& o) { return agents::mark_estimate(*desk_, o); }
Result<std::string> Engine::lessons(const LessonOptions& o) { return agents::lessons(*desk_, o); }
Result<Found> Engine::look(const FindingOptions& o) { return agents::find(*desk_, o); }
Result<std::string> Engine::find(const FindingOptions& o) {
  const auto f = look(o);
  if (!f) return std::unexpected(f.error());
  return f->text + (f->cost > 0 ? fmt::format("cost ${:.4f}\n", f->cost) : "");
}

Result<std::string> Engine::link(const ProvingOptions& o) {
  auto l = agents::link_tests(*desk_, o);
  if (!l) return std::unexpected(l.error());
  return std::move(l->text);
}
Result<std::string> Engine::link_estimate(const ProvingOptions& o) { return agents::link_estimate(*desk_, o); }
Result<std::string> Engine::prove(const std::string& block) { return agents::prove(*desk_, block); }
Result<Advised> Engine::advise(const shop::Catalogue& c, const shop::Wanted& wanted, const std::string& language) { return agents::advise(*desk_, c, wanted, language); }

Result<std::string> Engine::task(const std::string& description, const std::string& scope, const std::string& agent) {
  return agents::task(*desk_, description, scope, agent);
}
Result<std::string> Engine::debug(const std::string& symptom, const std::vector<std::string>& facts, const std::string& origin,
                                      const std::string& scope, const std::string& agent) {
  return agents::debug(*desk_, symptom, facts, origin, scope, agent);
}
Result<std::string> Engine::run_ticket(const std::string& id, bool force, const std::string& note, const std::string& agent) {
  return agents::run_ticket(*desk_, id, force, note, agent);
}
Result<std::string> Engine::notes(const std::string& request, const std::string& scope) { return agents::notes(*desk_, request, scope); }
Result<std::string> Engine::talk(const TalkOptions& options) { return agents::talk(*desk_, options); }
Result<std::string> Engine::ask(const std::string& block, const std::string& question, const std::string& ticket) {
  return agents::ask(*desk_, block, question, ticket);
}

LeafOutcome Engine::run_tester(const std::string& block, const std::string& ticket) { return agents::run_tester(*desk_, block, ticket); }
LeafOutcome Engine::run_worker(const std::string& block, const std::string& ticket, const std::string& task, const std::string& difficulty) {
  auto out = agents::run_worker(*desk_, {.block = block, .ticket = ticket, .task = task, .difficulty = difficulty});
  desk_->reindex();
  return out;
}

Result<build::TestRun> Engine::test(const std::string& block) {
  std::vector<std::string> labels;
  if (!block.empty() && block != "all") labels.push_back(block);
  auto r = desk_->tests->build_and_test(labels);
  desk_->reindex();
  return r;
}

std::string Engine::context_for(Role role, const std::string& block, const std::string& task) {
  return agents::context_for(*desk_, role, block, task);
}

}  // namespace kk::agents
