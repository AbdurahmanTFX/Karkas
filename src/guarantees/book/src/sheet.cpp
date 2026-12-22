#include "kk/guarantees/sheet.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::guarantees {

namespace {

Sheet::Give give_of(const Book& b, std::size_t part, const project::Give& g) {
  const auto& a = b.assembly();
  const auto& p = a.parts[part];
  Sheet::Give out;
  out.ref = fmt::format("{}.G{}", p.id(), g.id);
  out.claim = g.claim.str();
  out.means = words_of(b.schema().words, {&g.claim}, true);
  out.trust = g.trust;
  out.doubt = g.doubt;
  out.kill = g.kill;
  out.inner = g.inner;
  for (const auto u : evidence_of(a, part, g).units) {
    const auto& unit = b.graph().units[u];
    if (!unit.at.empty()) out.evidence.push_back({unit.name, unit.at.front().path, unit.at.front().from});
  }
  for (const auto& t : p.card->proofs) {
    if (t.part == p.name && t.id == g.id) out.tests.push_back(t.test);
  }
  const auto* old = b.behind(part);
  out.behind = old != nullptr && std::ranges::find(old->claims, &g) != old->claims.end();
  return out;
}

Sheet::Need need_of(const Book& b, const Support& s) {
  const auto& a = b.assembly();
  Sheet::Need out;
  out.ref = fmt::format("{}.A{}", a.parts[s.part].id(), s.need->id);
  out.claim = s.need->claim.str();
  out.means = words_of(b.schema().words, {&s.need->claim}, true);
  out.open = s.met == Met::Nobody || s.met == Met::Broken;
  std::vector<std::string> by;
  for (const auto& [part, g] : s.by) by.push_back(fmt::format("{}.G{}", a.parts[part].id(), g->id));
  out.by = by.empty() ? std::string(to_string(s.met)) + (s.met == Met::Trusted ? " " + s.need->by : "") : base::join(by, ", ");
  return out;
}

const Support* support_of(const Assembly& a, const project::Need* need) {
  const auto it = std::ranges::find(a.support, need, &Support::need);
  return it == a.support.end() ? nullptr : &*it;
}

}  // namespace

Sheet sheet_of(const Book& b, std::string_view scope) {
  Sheet out;
  out.scope = scope;
  const auto* card = scope.empty() ? nullptr : b.schema().find(scope);
  if (!scope.empty() && card == nullptr) return out;
  const auto& a = b.assembly();
  for (std::size_t i = 0; i < a.parts.size(); ++i) {
    const auto& p = a.parts[i];
    if (!scope.empty() && p.block != scope && !b.schema().is_under(scope, p.block)) continue;
    ++out.all;
    out.marked += p.gives.empty() ? 0 : 1;
    if (b.behind(i) != nullptr) out.stale.push_back(p.id());
  }
  out.leaf = card != nullptr && card->has_code();
  if (!out.leaf) {
    const auto f = formula_of(a, scope);
    for (const auto& g : f.gives) out.gives.push_back(give_of(b, g.part, *g.give));
    for (const auto& n : f.needs) {
      if (const auto* s = support_of(a, n.need)) out.needs.push_back(need_of(b, *s));
    }
    return out;
  }
  const auto [first, last] = a.of(scope);
  for (auto i = first; i < last; ++i) {
    const auto& p = a.parts[i];
    Sheet::Part part;
    part.id = p.id();
    part.name = p.name;
    part.state = state_of(p);
    part.lines = p.lines;
    for (const auto u : p.units) part.functions.push_back(b.graph().units[u].name);
    const auto* old = b.behind(i);
    part.behind = old != nullptr && old->rest;
    for (const auto* g : p.gives) part.gives.push_back(give_of(b, i, *g));
    for (const auto* n : p.needs) {
      if (const auto* s = support_of(a, n)) part.needs.push_back(need_of(b, *s));
    }
    out.parts.push_back(std::move(part));
  }
  return out;
}

}  // namespace kk::guarantees
