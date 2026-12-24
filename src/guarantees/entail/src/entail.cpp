#include "kk/guarantees/entail.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/project/claim.hpp"
#include "kk/project/words.hpp"

namespace kk::guarantees {

using project::ArgRole;
using project::Claim;
using project::Kinship;
using project::Words;

namespace {

enum class Fit { None, Same, Stronger, Weaker, Part };

// How the word of the claim stands to the word that is asked for, in a place of this role.
Fit fit(const Words& w, const std::string& have, const std::string& want, ArgRole role) {
  if (have == want) return Fit::Same;
  if (w.sub(want, have)) return role == ArgRole::In ? Fit::Stronger : Fit::Weaker;   // the claim is more general
  if (w.sub(have, want)) return role == ArgRole::Out ? Fit::Stronger : Fit::Weaker;  // the claim is more special
  if (role != ArgRole::Inv && w.within(have, want)) return Fit::Part;
  return Fit::None;
}

}  // namespace

std::string_view to_string(Level l) {
  switch (l) {
    case Level::Exact: return "exact";
    case Level::Plugin: return "plugin";
    case Level::Part: return "part";
    case Level::Weaker: return "weaker";
    case Level::Related: return "related";
  }
  return "";
}

const Profile& Profile::v11() {
  static const Profile p;
  return p;
}

const Profile& Profile::legacy() {
  static const Profile p = [] {
    Profile x;
    x.name = "legacy";
    x.roles = x.guarded = x.kinship = x.defines = x.rules = false;
    x.narrow = x.other = 1.0;
    x.max_set = 6;
    x.candidates = 0;
    return x;
  }();
  return p;
}

const Profile* Profile::named(std::string_view name) {
  for (const auto* p : {&v11(), &legacy()}) {
    if (p->name == name) return p;
  }
  return nullptr;
}

std::optional<Level> claim_level(const Words& words, const Claim& have, const Claim& want, const Profile& p) {
  if (have.args.size() != want.args.size()) return std::nullopt;
  const auto kin = have.pred == want.pred ? Kinship::Same : p.kinship ? words.kinship(have.pred, want.pred) : Kinship::None;
  if (kin == Kinship::None) return std::nullopt;
  // The roles are those of the more general predicate; an unknown predicate has inputs only.
  const auto* roles = words.predicate(kin == Kinship::Sub ? want.pred : have.pred);
  bool same = true, part = false, weaker = false;
  for (std::size_t i = 0; i < have.args.size(); ++i) {
    auto role = roles != nullptr && i < roles->roles.size() ? roles->roles[i] : ArgRole::In;
    if (!p.roles) role = ArgRole::Out;
    switch (fit(words, have.args[i], want.args[i], role)) {
      case Fit::None: return std::nullopt;
      case Fit::Same: break;
      case Fit::Stronger: same = false; break;
      case Fit::Weaker: same = false, weaker = true; break;
      case Fit::Part: same = false, part = true; break;
    }
  }
  if (part && (weaker || kin == Kinship::Super || kin == Kinship::Sibling)) return std::nullopt;
  if (kin == Kinship::Sibling) return Level::Related;
  if (weaker || kin == Kinship::Super) return Level::Weaker;
  if (part) return Level::Part;
  return same && kin == Kinship::Same ? Level::Exact : Level::Plugin;
}

std::optional<Guard> guard(const Words& words, const std::vector<std::string>& when, const std::vector<std::string>& situation, const Profile& p) {
  Guard g;
  for (const auto& w : when) {
    if (p.guarded && std::ranges::any_of(situation, [&](const std::string& c) { return words.excludes(c, w); })) return std::nullopt;
    const bool full = std::ranges::any_of(situation, [&](const std::string& c) { return words.sub(c, w); });
    const bool narrow = !full && std::ranges::any_of(situation, [&](const std::string& c) { return words.sub(w, c); });
    if (full || (narrow && !p.guarded)) {
      ++g.held;
      continue;
    }
    if (!p.guarded) return std::nullopt;
    g.factor *= narrow ? p.narrow : p.other;
    g.foreign.push_back(w);
  }
  return g;
}

bool meets(const Words& words, const Claim& have, const Claim& want) {
  const auto level = claim_level(words, have, want);
  if (level != Level::Exact && level != Level::Plugin) return false;
  const auto g = guard(words, have.when, want.when);
  return g && g->foreign.empty();
}

}  // namespace kk::guarantees
