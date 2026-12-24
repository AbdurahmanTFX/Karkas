#pragma once
// The worker of one block: its runs with routing and escalation, and what it answered (11, 12).
#include <functional>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/leaf_tools.hpp"
#include "kk/build/repair.hpp"

namespace kk::agents {

// What a worker is sent to do at a block.
struct WorkerJob {
  std::string block;
  std::string ticket = {};      // "" = outside tickets
  std::string task = {};
  std::string difficulty = {};  // S | M | L, for the router
  std::string prompt = "worker";
  std::string tier = {};        // "" = a pin of the human or the router chooses
  // Auto approves the worker's card diff in its run, which goes on (ADR 0026).
  LeafToolHost::ApproveNow approve_now = {};
  build::Baseline before = {};         // what was broken before the ticket
  std::vector<std::string> keep = {};  // tests, from the project root, that show what is still broken: not its to change (docs/adr/0100)
};

LeafOutcome run_worker(Desk& desk, const WorkerJob& job);

void clear_unfinished(Desk& desk, const std::function<bool(const std::string& block, const std::string& reason)>& which);

// block -> what the report says it still needs (docs/adr/0086).
std::vector<std::pair<std::string, std::string>> read_left(const nlohmann::json& rep);

}  // namespace kk::agents
