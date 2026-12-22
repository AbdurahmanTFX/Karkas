#pragma once
// Does one claim give what another asks for (docs/adr/0095)? Computed from the dictionary, no model involved.
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/project/claim.hpp"
#include "kk/project/words.hpp"

namespace kk::guarantees {

// How well a claim fits a need, best first.
enum class Level {
  Exact,    // the same words
  Plugin,   // it gives at least what is asked: a stronger claim stands in for a weaker one
  Part,     // it gives it for a part of the thing
  Weaker,   // it is about something more special than what is asked, or says less of it
  Related,  // another predicate of the same family
};
std::string_view to_string(Level l);

// The settings of a comparison, all of them in one place. A profile a measurement was announced with is never changed: new
// values are a new profile.
struct Profile {
  std::string name = "v1.1";
  bool roles = true;      // the arguments go by their roles; false: every one is an output
  bool guarded = true;    // a claim under a foreign condition is worth less; false: it is dropped
  bool kinship = true;    // predicates are kinds of each other
  bool defines = true;    // preserve.defines cuts the blocks that define an area; false: exclude_area cuts by the first area
  bool rules = true;      // the rules of the project add what they expect
  bool closure = true;    // who supplies what the found ones rest on comes with them
  std::array<double, 5> weight{1.0, 0.9, 0.6, 0.4, 0.3};  // by Level
  double narrow = 0.7;    // the condition of the claim holds in a part of the situation
  double other = 0.5;     // it speaks of another situation
  double bonus = 0.1;     // for each condition that holds
  double rule_weight = 0.5;
  std::size_t max_set = 4;      // blocks in one home
  std::size_t candidates = 12;  // blocks tried for a home, a tie at the end whole; 0 = all
  std::size_t max_homes = 20;
  static const Profile& v11();
  static const Profile& legacy();                      // the prototype on zstd, July 2026
  static const Profile* named(std::string_view name);  // nullptr: unknown
};

// How `have` fits `want`, conditions aside; nothing when it does not.
std::optional<Level> claim_level(const project::Words& words, const project::Claim& have, const project::Claim& want, const Profile& p = Profile::v11());

// What the conditions of a claim are worth in a situation.
struct Guard {
  double factor = 1.0;
  int held = 0;                      // conditions that hold
  std::vector<std::string> foreign;  // the ones that do not hold for sure
};
// Nothing when a condition of the claim cannot hold there.
std::optional<Guard> guard(const project::Words& words, const std::vector<std::string>& when, const std::vector<std::string>& situation, const Profile& p = Profile::v11());

// `have` may stand where `want` is needed: exact or stronger, and every condition it holds under is one of `want`'s.
bool meets(const project::Words& words, const project::Claim& have, const project::Claim& want);

}  // namespace kk::guarantees
