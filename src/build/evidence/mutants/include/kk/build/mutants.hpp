#pragma once
// Does a test check what the code promises (docs/adr/0095)? The code is changed a little, one change at a time, in the copy of
// the project: a test that still passes would not have noticed. A guarantee whose tests notice enough of the changes
// (project::tests_vouch) is trusted by its tests and no longer only by whoever read the code.
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/build/rig.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/project/lang.hpp"

namespace kk::build {

// A small wrong change of a text.
struct Mutation {
  std::string kind;               // compare | logic | arithmetic | bound | constant | condition | arguments | call | assignment
  int line = 0;
  std::size_t from = 0, to = 0;   // the bytes it replaces
  std::string text;               // what stands there instead
  std::string shown;              // "i < n -> i <= n"
};
// In these lines, in the order of the text. Read from the words of the language, not from its grammar: what does not build is
// told by the build.
std::vector<Mutation> mutations_of(const project::Language& lang, std::string_view text, const std::vector<int>& lines);
std::string mutated(std::string_view text, const Mutation& m);

struct Mutant {
  std::string file;  // from the root of the project
  Mutation change;
};
// `most` of them, every kind in its turn; the same ones for the same seed.
std::vector<Mutant> choose_mutants(std::vector<Mutant> all, int most, std::string_view seed);

struct GuaranteeCheck {
  std::string ref;                  // "lib.fse:table.G1"
  std::vector<std::string> tests;   // that check it, by its card
  int killed = 0, alive = 0;
  int broken = 0;                   // did not build: not counted
  std::vector<Mutant> elsewhere;    // of the alive ones: another test noticed it, the change breaks something else
  std::vector<Mutant> survivors;    // of the alive ones: no test noticed it that was asked
  [[nodiscard]] double kill_rate() const { return share(killed); }              // of its own tests
  [[nodiscard]] double noticed() const { return share(killed + static_cast<int>(elsewhere.size())); }  // of any of them

 private:
  [[nodiscard]] double share(int of) const { return killed + alive == 0 ? 0 : static_cast<double>(of) / (killed + alive); }
};
// What the tests said of each change: the guarantees of one function are asked about the same ones.
struct Seen {
  struct Change {
    std::optional<bool> builds;
    std::map<std::string, bool> passed;  // by test
  };
  std::map<std::string, Change> changes;  // by its file, place and text
};
struct CheckOptions {
  int most = 20;                    // changes that build
  std::vector<std::string> others;  // tests of the other guarantees: asked about what its own tests did not notice
  Seen* seen = nullptr;             // kept from one guarantee to the next: nothing is built or asked twice
  std::function<void(std::string_view)> on_mutant;
};
// Changes the lines its tests run in the functions that are its evidence, or in its part when none is named. An error when it has
// no test on its card, or when one of them fails already.
Result<GuaranteeCheck> check_guarantee(IRig& rig, const guarantees::Assembly& a, std::string_view ref, const CheckOptions& o = {});

std::string to_text(const GuaranteeCheck& c);

}  // namespace kk::build
