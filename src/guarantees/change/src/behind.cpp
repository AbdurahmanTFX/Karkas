// Which formulas were written for other code.
#include <fmt/format.h>
#include <algorithm>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/guarantees/parts.hpp"
#include "kk/project/schema.hpp"

namespace kk::guarantees {

using project::Give;

namespace {

// The unit a name on a card means: of the part, else of the block.
std::optional<std::size_t> unit_of(const Assembly& a, std::size_t part, std::string_view name) {
  const auto& g = *a.graph;
  const auto [first, last] = g.of(a.parts[part].block);
  std::optional<std::size_t> found;
  for (auto u = first; u < last; ++u) {
    if (g.units[u].name != name && g.units[u].plain() != name) continue;
    if (a.of_unit[u] == part) return u;
    if (!found) found = u;
  }
  return found;
}

bool a_document(const Give& g, std::string_view name) { return g.trust == "requirement" || name.find('/') != std::string_view::npos; }

// The functions of a part that are evidence of some guarantee.
std::set<std::size_t> evidence_units(const Assembly& a, std::size_t part) {
  std::set<std::size_t> out;
  for (const auto* g : a.parts[part].gives) {
    const auto e = evidence_of(a, part, *g);
    out.insert(e.units.begin(), e.units.end());
  }
  return out;
}

// What units_hash() would have said when the function had its old name.
std::string hash_as(const Assembly& a, std::vector<std::size_t> units, const std::string& old_name, std::size_t now) {
  std::vector<std::string> lines{old_name + " " + a.graph->units[now].hash};
  for (const auto u : units) lines.push_back(a.graph->units[u].name + " " + a.graph->units[u].hash);
  std::ranges::sort(lines);
  return base::xxh3_hex(base::join(lines, "\n"));
}

}  // namespace

Evidence evidence_of(const Assembly& a, std::size_t part, const Give& g) {
  Evidence e;
  for (const auto& name : g.evidence) {
    const auto u = unit_of(a, part, name);
    if (u) {
      e.units.push_back(*u);
      if (a.of_unit[*u] != part) e.outside.push_back(name);
    } else if (!a_document(g, name)) {
      e.missing.push_back(name);
    }
  }
  std::ranges::sort(e.units);
  e.units.erase(std::ranges::unique(e.units).begin(), e.units.end());
  return e;
}

std::string evidence_hash(const Assembly& a, std::size_t part, const Give& g) {
  const auto e = evidence_of(a, part, g);
  return e.units.empty() ? std::string() : units_hash(*a.graph, e.units);
}

std::string rest_hash(const Assembly& a, std::size_t part) {
  const auto named = evidence_units(a, part);
  std::vector<std::size_t> rest;
  std::ranges::copy_if(a.parts[part].units, std::back_inserter(rest), [&](std::size_t u) { return !named.contains(u); });
  return units_hash(*a.graph, rest);
}

std::vector<Behind> behind(const Assembly& a) {
  std::vector<Behind> out;
  for (std::size_t i = 0; i < a.parts.size(); ++i) {
    const auto& p = a.parts[i];
    const auto* decl = p.card->part(p.name);
    if (decl == nullptr || decl->code.empty()) continue;
    Behind b;
    b.part = i;
    b.rest = decl->code != rest_hash(a, i);
    for (const auto* g : p.gives) {
      const auto e = evidence_of(a, i, *g);
      if (!e.missing.empty() || !e.outside.empty() || g->at != evidence_hash(a, i, *g)) b.claims.push_back(g);
    }
    if (b.rest || !b.claims.empty()) out.push_back(std::move(b));
  }
  return out;
}

std::vector<Rename> renames(const Assembly& a) {
  std::vector<Rename> out;
  for (std::size_t i = 0; i < a.parts.size(); ++i) {
    const auto [first, last] = a.graph->of(a.parts[i].block);
    for (const auto* g : a.parts[i].gives) {
      const auto e = evidence_of(a, i, *g);
      if (e.missing.size() != 1 || g->at.empty()) continue;
      std::vector<std::size_t> fits;
      for (auto u = first; u < last; ++u) {
        if (hash_as(a, e.units, e.missing.front(), u) == g->at) fits.push_back(u);
      }
      if (fits.size() != 1) continue;
      const Rename r{a.parts[i].block, e.missing.front(), a.graph->units[fits.front()].name};
      if (std::ranges::none_of(out, [&](const Rename& x) { return x.block == r.block && x.from == r.from; })) out.push_back(r);
    }
  }
  return out;
}

std::vector<project::Issue> check_formulas(const Assembly& a) {
  std::vector<project::Issue> out;
  auto say = [&](const char* code, const project::Block& b, int line, int col, std::string message) {
    project::Issue i;
    i.code = code;
    i.severity = 'W';
    i.block = b.id;
    i.message = std::move(message);
    i.loc.file = b.file;
    i.loc.line = line;
    i.loc.col = col;
    out.push_back(std::move(i));
  };
  for (const auto& b : behind(a)) {
    const auto& p = a.parts[b.part];
    const auto* decl = p.card->part(p.name);
    std::vector<std::string> ids;
    for (const auto* g : b.claims) {
      if (g->at != evidence_hash(a, b.part, *g)) ids.push_back(g->ref());
    }
    if (ids.empty() && !b.rest) continue;  // the evidence only moved: G31
    say("G30", *p.card, decl->line, decl->col,
        b.rest ? fmt::format("the code of part {} changed outside the evidence of its guarantees: the formula has to be looked at", p.name)
               : fmt::format("the code changed under {}: do they still hold?", base::join(ids, ", ")));
  }
  for (std::size_t i = 0; i < a.parts.size(); ++i) {
    for (const auto* g : a.parts[i].gives) {
      const auto e = evidence_of(a, i, *g);
      for (const auto& name : e.missing) say("G31", *a.parts[i].card, g->line, g->col, fmt::format("{}: its evidence '{}' is not in the code any more", g->ref(), name));
      for (const auto& name : e.outside) {
        const auto other = a.of_unit[*unit_of(a, i, name)];
        say("G31", *a.parts[i].card, g->line, g->col, fmt::format("{}: its evidence '{}' belongs to the part {}", g->ref(), name, a.parts[other].id()));
      }
    }
  }
  for (const auto& b : a.schema->blocks) {
    if (b.parts.size() < 2) continue;
    for (const auto& circle : cut_circles(*a.graph, parts_of(*a.graph, b))) {
      std::vector<std::string> names;
      for (const auto u : circle) names.push_back(a.graph->units[u].name + " in " + a.parts[a.of_unit[u]].name);
      say("G32", b, b.parts.front().line, b.parts.front().col, fmt::format("functions that call each other in a circle are in several parts: {}", base::join(names, ", ")));
    }
  }
  for (const auto& circle : a.circles) {
    const auto at = a.find(std::string_view(circle.front()).substr(0, circle.front().rfind('.')));
    if (at) say("G33", *a.parts[*at].card, a.parts[*at].card->line, 1, fmt::format("these guarantees rest on each other, only a test of the whole or a human can say that they hold: {}", base::join(circle, ", ")));
  }
  for (const auto& s : a.support) {
    if (s.met != Met::Broken || s.by.empty()) continue;  // a name that is gone is G23
    say("G34", *a.parts[s.part].card, s.need->line, s.need->col, fmt::format("{} needs {}, and {} says {}", s.need->ref(), s.need->claim.str(), s.need->by, s.by.front().second->claim.str()));
  }
  return out;
}

}  // namespace kk::guarantees
