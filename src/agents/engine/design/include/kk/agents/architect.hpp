#pragma once
// The architect: the cards and the api/ of a place, and the correction of cards with errors (13.1, docs/adr/0072, 0086).
#include <set>
#include <string>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/leaf_outcome.hpp"
#include "kk/agents/types.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

// A ticket found errors in the cards: corrected before its first agent.
struct Corrected {
  bool cancelled = false;
  std::string files, change, error;
};

// The blocks whose api/ is frozen.
std::set<std::string> frozen_set(const fs::path& root);

LeafOutcome run_architect(Desk& desk, const std::string& block, const std::string& tid);

// `request`: what to change, one sentence; the errors of the cards and those cards are added to it.
AgentSpec cards_spec(Desk& desk, const project::Schema& s, const std::string& request);

// The change the architect ended its run with, stored for the human; "" without one.
std::string proposed_by_architect(Desk& desk, const AgentResult& res, const std::string& from);

Corrected correct_cards(Desk& desk, const project::Schema& s, const std::string& tid, const std::vector<std::string>& scope);

}  // namespace kk::agents
