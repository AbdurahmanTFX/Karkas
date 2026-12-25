#pragma once
// Formulas written by a model (docs/adr/0095): part by part, the parts one uses before it, each from its own code and what the
// parts around it say. The program checks every answer and writes it; what is wrong goes back to the model.
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/marking_options.hpp"
#include "kk/base/error.hpp"
#include "kk/models/tokens.hpp"

namespace kk::agents {

struct Marked {
  std::string text;                // which parts got a formula, which did not and why, what is left, what it cost
  std::vector<std::string> parts;  // that got one
  models::Tokens tokens;
  double cost = 0;
};
Result<Marked> mark(Desk& desk, const MarkingOptions& o);
// What it would take: the parts in their order with the size of their requests, and the price at the list price of the model.
// Nothing is asked and nothing written.
Result<std::string> mark_estimate(Desk& desk, const MarkingOptions& o);

// The formulas there are as lessons for a model of one's own (docs/adr/0097), written to a file: {"messages": [system, user, assistant],
// "karkas": {"project", "part", "trust", "model", "fold"}} a line. The question is the one the marker is asked when only the parts before
// this one have their formula, the answer the first one that gives this formula. No model is asked and no card written; what is no
// lesson is said with the reason.
Result<std::string> lessons(Desk& desk, const LessonOptions& o);

// The formulas an agent left behind when it changed the code of these blocks. `said` is what its report says of them, one
// {"part", "holds", "gives", "needs", "gone", "words"} a part, null when it says nothing: that is written to the cards. The
// answer is what it still has to say, what is wrong with what it said, or who relied on what is gone; "" when nothing is open.
std::string take_formulas(Desk& desk, const std::vector<std::string>& blocks, const nlohmann::json& said);

}  // namespace kk::agents
