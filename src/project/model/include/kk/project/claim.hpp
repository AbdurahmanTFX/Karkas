#pragma once
// The formula of a part of a block (docs/adr/0095): claims a program can compare, and the lines of a card that hold them:
// area, part, give, need, proof. What the words mean is in words.ksl (project.words); here only the notation is known.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/ksl.hpp"

namespace kk::project {

// "displays(cli_option, long_help) @verbose": a predicate, one to three words, the conditions under which it holds.
struct Claim {
  std::string pred;
  std::vector<std::string> args;
  std::vector<std::string> when;  // sorted, each once
  [[nodiscard]] std::string str() const;
  auto operator<=>(const Claim&) const = default;
};
// Reads "pred(a, b) @c1 @c2" and the notation of a task, "pred(a, b) when c1 & c2". The column of an error counts from 1
// inside `text`.
Result<Claim> parse_claim(std::string_view text);

// "lib.fse:table.G2": a guarantee (G) or a need (A) of a part; without the block it is a part of the same card.
struct ClaimRef {
  std::string block;
  std::string part;
  char letter = 'G';
  int id = 0;
  [[nodiscard]] std::string str() const;
  auto operator<=>(const ClaimRef&) const = default;
};
std::optional<ClaimRef> parse_claim_ref(std::string_view s);

// "area defines=format implements=decompressor": what the block is the source of truth for, what it only follows.
struct AreaDecl {
  std::vector<std::string> defines, implements;
  Trivia trivia;
  int line = 0;
  int col = 0;
};

// "part <name> [code=<hash>] <function or file>...": a narrow piece of a leaf with a formula of its own. A file stands for
// everything in it that no other part names; a part that names nothing takes what is left of the block.
struct PartDecl {
  std::string name;
  std::string code;                // hash of its code when the formula was written ("" = it has none yet)
  std::vector<std::string> units;  // functions, "<file>:<function>" for a name the block defines twice, files
  Trivia trivia;
  int line = 0;
  int col = 0;
};

// "give <part>.G<n> <claim> ...": what the part guarantees.
struct Give {
  std::string part;
  int id = 0;
  Claim claim;
  bool inner = false;                 // kind=impl: how it works inside, nothing a caller relies on
  std::string trust = "code";         // code | requirement | test | human
  std::vector<std::string> evidence;  // functions of the part, or where the requirement is written
  std::string at;                     // hash of the evidence
  std::string rely;                   // the needs and guarantees it rests on, with & | and brackets ("" = every need of the part)
  std::string doubt;                  // the author thinks the code is wrong here
  double kill = -1;                   // share of the mutants of the evidence that the proofs kill (-1 = not measured)
  Trivia trivia;
  int line = 0;
  int col = 0;
  [[nodiscard]] std::string ref() const;  // "sequences.G2"
};

// Are the tests enough to trust a guarantee? `own`: the share of the small wrong changes of its evidence its proofs notice, `all`: the share
// they notice together with the other tests of the block. Half of them by its own; or some of them and four of five together, for the
// functions that keep one promise often keep another one too.
inline constexpr double kOwnEnough = 0.5, kAllEnough = 0.8;
bool tests_vouch(double own, double all);

// "need <part>.A<n> <claim> [by=...]": what the part relies on from others.
struct Need {
  std::string part;
  int id = 0;
  Claim claim;
  std::string by;  // "" = found by the program | <part>.G<n> | <block>:<part>.G<n> | <block> | outside
  Trivia trivia;
  int line = 0;
  int col = 0;
  [[nodiscard]] std::string ref() const;  // "sequences.A1"
};

// "proof <part>.G<n> "<test>"": a test that checks the guarantee.
struct Proof {
  std::string part;
  int id = 0;
  std::string test;
  Trivia trivia;
  int line = 0;
  int col = 0;
  [[nodiscard]] std::string ref() const;
};

}  // namespace kk::project
