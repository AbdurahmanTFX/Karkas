#pragma once
// Nodes chosen by what they guarantee (docs/adr/0096). Nodes and guarantees make a lattice: the more is asked, the fewer nodes give all
// of it, and the smallest choices that do are offered. What nodes have in common is said in the most special words that fit all of them.
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/claim.hpp"
#include "kk/shop/catalogue.hpp"

namespace kk::shop {

enum class Fit {
  Exact,     // the same words
  Stronger,  // at least what is asked
  Kind,      // it does so for one kind of what is asked: keeps(session) where keeps(kept_thing) is asked
  Near,      // it does something like it, or only under a condition that was not named
};
std::string_view to_string(Fit f);

// A guarantee of a node beside what somebody needs.
struct Cover {
  project::Claim need;
  std::string node;
  std::string give;  // "cache.G3"
  project::Claim claim;
  Fit fit = Fit::Exact;
};

struct Option {
  std::vector<std::string> nodes;   // the choice; what one of them takes with it is not named again
  std::vector<std::string> blocks;  // every block that comes, what another one takes before it
  std::vector<Cover> covers;        // one for each need somebody gives
  std::vector<std::string> also;    // what comes unasked: "cache.G4"
};

struct Choice {
  std::vector<Option> options;       // the fewest blocks first, then the least that nobody asked for
  std::vector<project::Claim> open;  // needs no node gives
  std::vector<Cover> closest;        // to them (not "near": windows.h makes nothing of that word)
  bool cut = false;                  // there are more options
};

// The guarantee of a node that is the closest to a need; nothing when it has none like it.
std::optional<Cover> cover_of(const Catalogue& c, const Node& n, const project::Claim& need);

// What a person writes: a claim, "drops(session) @expired", or a guarantee of a node, "sessions.G2".
Result<project::Claim> need_of(const Catalogue& c, std::string_view text);

// `may`: the nodes a choice may name; what one of them takes comes along all the same.
Choice pick(const Catalogue& c, const std::vector<project::Claim>& needs, std::size_t most = 5, const std::function<bool(const Node&)>& may = {});

struct Shared {
  project::Claim claim;            // "drops(kept_thing) @expired"
  std::vector<std::string> gives;  // "cache.G3", "sessions.G2"
};
// Nodes and all they have in common; nobody else has all of it.
struct Family {
  std::vector<std::string> nodes;  // by name
  std::vector<Shared> shares;
};
Family common(const Catalogue& c, const std::vector<std::string>& nodes);
// Every family of two nodes and more, the largest first.
std::vector<Family> families(const Catalogue& c);

}  // namespace kk::shop
