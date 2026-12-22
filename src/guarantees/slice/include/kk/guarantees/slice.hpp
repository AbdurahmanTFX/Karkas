#pragma once
// What somebody needs to work on one part (docs/adr/0095): its code whole, and of the parts around it what they guarantee and
// the signatures that cross the border, never their code.
#include <cstddef>
#include <string>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/words.hpp"

namespace kk::guarantees {

struct SliceOptions {
  int budget = 0;                    // tokens; 0 = no limit. The code of the part is never cut, neighbours are, the least tied first
  std::vector<std::size_t> only;     // units whose code is wanted; the others of the part by their signatures. Empty: all
  bool code = true;
  bool far = true;                   // the blocks behind the neighbours, by name
};
struct Slice {
  std::string text;
  int tokens = 0;
  std::vector<std::string> truncated;  // neighbours that did not fit
};
Slice slice_of(const Assembly& a, std::size_t part, const SliceOptions& o = {});

// The words of the dictionary for whoever writes the formula of a part, as lines of words.ksl: types that its formula, the parts
// around it or its own code speak of with what they mean, of the others the names; every condition and area.
std::string words_near(const Assembly& a, std::size_t part);
// "  decodes(in) "reads the element X ..."", a predicate a line.
std::string predicates_text(const project::Words& words);
// "@full: no room is left", a line for each type and condition these claims use that says what it means; with `predicates` for
// each predicate too. For somebody who reads only a few of them.
std::string words_of(const project::Words& words, const std::vector<const project::Claim*>& claims, bool predicates = false);

// The code of some units with the comments above them, each piece under "path:from-to"; pieces that touch are one.
std::string code_of(const Assembly& a, const std::vector<std::size_t>& units);
// "int build_table(int n)": the head of a unit, one line; from its declaration in a header when it has one.
std::string signature_of(const Assembly& a, std::size_t unit);
// The first line of the comment above it that says something: four words or more, no licence. "" = none.
std::string comment_of(const Assembly& a, std::size_t unit);

}  // namespace kk::guarantees
