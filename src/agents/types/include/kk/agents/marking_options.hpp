#pragma once
// Which parts get their formula from a model (docs/adr/0095), and which formulas another model learns from (docs/adr/0097).
#include <string>
#include <vector>

namespace kk::agents {

struct MarkingOptions {
  std::string what = {};    // a part "lib.fse:table", a block or a group; "" = the project
  bool behind = false;      // only the parts whose code changed under their formula
  bool again = false;       // also those whose formula is in order
  bool afresh = false;      // the formulas that are there go first, whoever wrote or confirmed them: another model writes them without seeing them
  std::string about = {};   // only parts without a formula whose code speaks of this text, the best first: `parts` or [spec] fog of them
  std::vector<std::string> found = {};  // with `about`: parts a search came upon; those near them count more
  int parts = 0;            // at most so many; 0 = all
  double budget_usd = -1;   // instead of [spec] budget_usd; -1 = that one
  std::string ticket = {};  // the runs belong to it
};

struct LessonOptions {
  std::string file = {};       // where they go, a line of JSON each
  std::string what = {};       // of a part, a block or a group; "" = the project
  std::string trust = "test";  // only formulas whose guarantees are all vouched for: by tests or a human, by a "human", or "code": by nobody
};

}  // namespace kk::agents
