#pragma once
// The worker of one block: its runs with routing and escalation, and what it answered (11, 12).
#include <functional>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/repair.hpp"
#include "kk/agents/tools.hpp"

namespace kk::agents {

// approve_now: Auto approves the worker's card diff in its run, which goes on (ADR 0026).
LeafOutcome run_worker(Desk& desk, const std::string& block, const std::string& tid, const std::string& task,
                       const std::string& difficulty, const std::string& prompt_name = "worker",
                       const std::string& fixed_tier = "", const LeafToolHost::ApproveNow& approve_now = {},
                       const Baseline& before = {});

void clear_unfinished(Desk& desk, const std::function<bool(const std::string& block, const std::string& reason)>& which);

// block -> what the report says it still needs (docs/adr/0086).
std::vector<std::pair<std::string, std::string>> read_left(const nlohmann::json& rep);

}  // namespace kk::agents
