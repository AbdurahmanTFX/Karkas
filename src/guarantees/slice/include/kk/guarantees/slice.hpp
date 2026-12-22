#pragma once
// What somebody needs to work on one part (docs/adr/0095): its code whole, and of the parts around it what they guarantee and
// the signatures that cross the border, never their code.
#include <cstddef>
#include <string>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/guarantees/assembly.hpp"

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

// The code of some units with the comments above them, each piece under "path:from-to"; pieces that touch are one.
std::string code_of(const Assembly& a, const std::vector<std::size_t>& units);
// "int build_table(int n)": the head of a unit, one line; from its declaration in a header when it has one.
std::string signature_of(const Assembly& a, std::size_t unit);
// The first line of the comment above it that says something: four words or more, no licence. "" = none.
std::string comment_of(const Assembly& a, std::size_t unit);

}  // namespace kk::guarantees
