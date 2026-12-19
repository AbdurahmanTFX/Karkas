#include "kk/agents/engine.hpp"

#include <utility>

#include "kk/agents/adapt.hpp"
#include "kk/agents/approve.hpp"
#include "kk/agents/ask.hpp"
#include "kk/agents/context.hpp"
#include "kk/agents/design.hpp"
#include "kk/agents/implement.hpp"
#include "kk/agents/launcher.hpp"
#include "kk/agents/tester.hpp"
#include "kk/agents/ticket.hpp"
#include "kk/agents/worker.hpp"

namespace kk::agents {

kk::Result<std::unique_ptr<Engine>> Engine::create(fs::path root, core::Config cfg, EngineOptions opts) {
  auto desk = Desk::open(std::move(root), std::move(cfg), std::move(opts));
  if (!desk) return std::unexpected(desk.error());
  return std::unique_ptr<Engine>(new Engine(std::move(*desk)));
}

Engine::Engine(std::unique_ptr<Desk> desk) : desk_(std::move(desk)) {}
Engine::~Engine() = default;

index::Index& Engine::index() { return *desk_->idx; }
const core::Config& Engine::config() const { return desk_->cfg; }

kk::Result<std::string> Engine::design(const std::string& idea, const Sketch* sketch) { return agents::design(*desk_, idea, sketch); }
kk::Result<std::string> Engine::expand(const std::string& block, bool all, const Sketch* sketch) {
  return agents::expand(*desk_, block, all, sketch);
}
kk::Result<std::string> Engine::approve(const std::string& what, const std::string& block) { return agents::approve(*desk_, what, block); }
kk::Result<std::string> Engine::reject(const std::string& change_id) { return agents::reject(*desk_, change_id); }
kk::Result<std::string> Engine::implement(const std::string& target) { return agents::implement(*desk_, target); }
kk::Result<std::string> Engine::adapt(const std::string& scope, bool direct, bool apply) { return agents::adapt(*desk_, scope, direct, apply); }
kk::Result<std::string> Engine::adapt_estimate(const std::string& scope, bool direct) { return agents::adapt_estimate(*desk_, scope, direct); }

kk::Result<std::string> Engine::task(const std::string& description, const std::string& scope, const std::string& agent) {
  return agents::task(*desk_, description, scope, agent);
}
kk::Result<std::string> Engine::debug(const std::string& symptom, const std::vector<std::string>& facts, const std::string& origin,
                                      const std::string& scope, const std::string& agent) {
  return agents::debug(*desk_, symptom, facts, origin, scope, agent);
}
kk::Result<std::string> Engine::run_ticket(const std::string& id, bool force, const std::string& note, const std::string& agent) {
  return agents::run_ticket(*desk_, id, force, note, agent);
}
kk::Result<std::string> Engine::notes(const std::string& request, const std::string& scope) { return agents::notes(*desk_, request, scope); }
kk::Result<std::string> Engine::ask(const std::string& block, const std::string& question, const std::string& ticket) {
  return agents::ask(*desk_, block, question, ticket);
}

LeafOutcome Engine::run_tester(const std::string& block, const std::string& ticket) { return agents::run_tester(*desk_, block, ticket); }
LeafOutcome Engine::run_worker(const std::string& block, const std::string& ticket, const std::string& task, const std::string& difficulty) {
  auto out = agents::run_worker(*desk_, {.block = block, .ticket = ticket, .task = task, .difficulty = difficulty});
  desk_->reindex();
  return out;
}

kk::Result<TestRun> Engine::test(const std::string& block) {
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
