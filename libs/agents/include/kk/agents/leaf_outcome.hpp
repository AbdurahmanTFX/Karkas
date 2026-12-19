#pragma once
// What the run of an agent over code ended with.
#include <string>
#include <utility>
#include <vector>

#include "kk/metrics/metrics.hpp"

namespace kk::agents {

struct LeafOutcome {
  std::string status;  // fixed | done | failed | not_here | needs_contract_change | needs_info | needs_tester | escalated
  std::string cause, fix, files, tests, api;
  std::vector<std::string> proposal;
  std::string proposal_error;  // why the worker's proposal was not usable as a KSL diff (if any)
  std::string api_note;        // what happened to the own api/ (values re-frozen, changed to the card)
  std::vector<std::pair<std::string, std::string>> left;  // block → what the report says it still needs (docs/adr/0086)
  std::string tier;
  int attempts = 0;
  metrics::Tokens tokens;
  double cost = 0;
  bool tests_ok = false;
  std::string test_text;
  std::vector<std::string> reads;  // paths read (journal checks)
};

}  // namespace kk::agents
