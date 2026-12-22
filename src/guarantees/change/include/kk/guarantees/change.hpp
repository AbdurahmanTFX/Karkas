#pragma once
// What a change of the code did to the formulas (docs/adr/0095): which are behind it, what was only renamed, who relied on
// what is gone. A formula stands on two kinds of hashes: `at=` of the functions that are evidence of a guarantee, `code=` of
// the rest of the part. A guarantee whose evidence did not change stands.
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/schema.hpp"

namespace kk::guarantees {

struct Evidence {
  std::vector<std::size_t> units;    // of the graph
  std::vector<std::string> outside;  // functions of the block that are in another part
  std::vector<std::string> missing;  // names nothing in the block answers to
};
// The functions a guarantee names; a document (src=requirement) is neither found nor missing.
Evidence evidence_of(const Assembly& a, std::size_t part, const project::Give& g);

// What `at=` and `code=` say when the formula is written now. "" for a guarantee without a function as evidence.
std::string evidence_hash(const Assembly& a, std::size_t part, const project::Give& g);
std::string rest_hash(const Assembly& a, std::size_t part);

struct Behind {
  std::size_t part = 0;
  bool rest = false;                         // something changed or is new that is evidence of nothing: the part is read again
  std::vector<const project::Give*> claims;  // whose evidence changed, is gone or belongs to another part now
};
// Parts whose formula was written for other code. A part without a formula is not behind, it has none.
std::vector<Behind> behind(const Assembly& a);

struct Rename {
  std::string block, from, to;
};
// Functions that are evidence and have another name now: the same code under a new name, the only one that fits.
std::vector<Rename> renames(const Assembly& a);

// G30 a formula behind its code, G31 evidence that is not in the part, G32 a part that cuts a circle of calls, G33 guarantees
// that rest on each other, G34 a need whose named supplier does not say it any more.
std::vector<project::Issue> check_formulas(const Assembly& a);

// The analyzer of the program: the drift checks and, where a card has parts, the checks of the formulas. What the index and
// `karkas check` use.
std::unique_ptr<analysis::ICodeAnalyzer> code_analyzer();
// The same checks from scratch, without an index.
std::vector<project::Issue> check_code(const project::Schema& schema);

// What two states of a project guarantee differently.
struct Delta {
  struct Line {
    char sign = '~';     // + new, - gone, ~ says something else
    std::string ref;     // "lib.fse:table.G1"
    std::string before, after;
  };
  struct Open {
    std::string ref;     // "lib.read:frame.A1"
    std::string claim;
    std::string was;     // who gave it before, "" for a new need
  };
  std::vector<Line> lines;
  std::vector<Open> open;            // needs nobody meets now that were met before or are new
  std::vector<std::string> shaken;   // guarantees that rest on them
  std::vector<std::string> scopes;   // blocks and groups that say something else to the outside; "" is the project
  std::vector<std::string> behind;   // parts whose code changed and whose formula nobody looked at
  [[nodiscard]] bool empty() const { return lines.empty() && open.empty() && behind.empty(); }
};
Delta delta_of(const Assembly& before, const Assembly& after);
std::string to_text(const Delta& d);

}  // namespace kk::guarantees
