#pragma once
// What the models that write formulas get to read, and the tools they answer with.
#include <cstddef>
#include <string>

#include "kk/agents/types.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"

namespace kk::agents {

Tool formula_tool();
Tool remarks_tool();
// The kinds of remarks a critic may make.
bool known_issue(const std::string& issue);

struct Request {
  std::string text;
  int code_tokens = 0;  // of the part alone
  bool partly = false;  // only what changed is asked about
};
// One part with its code, what its card promises, the parts around it and the words near it. With `old` only the code under the
// guarantees that are behind is shown and only they are asked about.
Request request_for(const guarantees::Assembly& a, std::size_t part, const guarantees::Behind* old, int budget);
// "G1 builds(table) ev=build_table", a line each.
std::string claims_of(const guarantees::PartNode& p);

}  // namespace kk::agents
