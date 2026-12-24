// What a block or a group says to the outside.
#include <fmt/format.h>
#include <algorithm>
#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/hash.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/project/schema.hpp"

namespace kk::guarantees {

Formula formula_of(const Assembly& a, std::string_view scope) {
  Formula f;
  f.scope = std::string(scope);
  const auto inside = [&](std::size_t k) { return scope.empty() || project::Schema::is_under(scope, a.parts[k].block); };
  std::set<std::string> says;
  for (const auto i : a.visible(scope)) {
    for (const auto* g : a.parts[i].gives) {
      if (g->inner) continue;
      f.gives.push_back({i, g});
      says.insert("give " + g->claim.str());
    }
  }
  for (const auto& s : a.support) {
    if (!inside(s.part)) continue;
    const bool by_us = (s.met == Met::Given || s.met == Met::Named) && std::ranges::any_of(s.by, [&](const auto& x) { return inside(x.first); });
    if (by_us) continue;
    f.needs.push_back({s.part, s.need, s.met});
    says.insert("need " + s.need->claim.str());
  }
  for (std::size_t i = 0; i < a.parts.size(); ++i) {
    if (!inside(i)) continue;
    ++f.parts;
    f.without += a.parts[i].gives.empty() ? 1 : 0;
  }
  f.hash = base::xxh3_hex(base::join(std::vector<std::string>(says.begin(), says.end()), "\n"));
  return f;
}

std::string to_text(const Assembly& a, const Formula& f) {
  std::string out = fmt::format("{}: {} part{}", f.scope.empty() ? "the project" : f.scope, f.parts, f.parts == 1 ? "" : "s");
  if (f.without > 0) out += fmt::format(", {} without a formula", f.without);
  out += "\n";
  if (!f.gives.empty()) out += "gives\n";
  for (const auto& g : f.gives) {
    out += fmt::format("  {}:{} {}{}\n", a.parts[g.part].block, g.give->ref(), g.give->claim.str(), g.give->trust == "code" ? "" : " src=" + g.give->trust);
  }
  if (!f.needs.empty()) out += "needs\n";
  for (const auto& n : f.needs) {
    std::vector<std::string> by;
    for (const auto& s : a.support) {
      if (s.need != n.need) continue;
      for (const auto& [part, g] : s.by) by.push_back(a.parts[part].block + ":" + g->ref());
    }
    out += fmt::format("  {}:{} {} <- {}\n", a.parts[n.part].block, n.need->ref(), n.need->claim.str(),
                       n.met == Met::Given || n.met == Met::Named ? base::join(by, ", ") : std::string(to_string(n.met)) + (n.met == Met::Trusted ? " " + n.need->by : ""));
  }
  return out;
}

std::string state_of(const PartNode& p) {
  if (!p.declared) return "fog";
  if (p.gives.empty()) return "stub";
  int all = 0, human = 0, checked = 0;
  for (const auto* g : p.gives) {
    if (g->inner) continue;
    ++all;
    human += g->trust == "human" ? 1 : 0;
    checked += g->trust == "human" || g->trust == "test" ? 1 : 0;
  }
  if (all == 0) return "carded";
  return human == all ? "human" : checked * 2 >= all ? "verified" : "carded";
}

}  // namespace kk::guarantees
