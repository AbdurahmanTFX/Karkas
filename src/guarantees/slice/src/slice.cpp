#include "kk/guarantees/slice.hpp"

#include <fmt/format.h>
#include <algorithm>
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "source.hpp"

namespace kk::guarantees {

namespace {

constexpr std::size_t kBorder = 20;  // signatures of one neighbour
constexpr std::size_t kFar = 20;     // blocks of the neighbours of the neighbours
constexpr std::size_t kCommon = 5;   // a file or a variable more parts than this touch is a custom of the project, no link

// A part tied to the one the slice is of.
struct Near {
  std::map<std::size_t, int> used;   // its units this part uses → how often
  std::map<std::size_t, int> uses;   // units of this part it uses
  std::set<std::string> flows;       // hidden links: an environment variable, a file
  [[nodiscard]] int weight() const {
    int n = static_cast<int>(flows.size());
    for (const auto& [_, k] : used) n += k;
    for (const auto& [_, k] : uses) n += k;
    return n;
  }
};

struct Slicer {
  const Assembly& a;
  std::size_t part;
  Source source;
  std::map<std::size_t, Near> near;
  std::vector<std::string> common;  // "env:HOME (12 other parts)"

  Slicer(const Assembly& assembly, std::size_t p) : a(assembly), part(p), source(assembly) {
    for (const auto& e : a.graph->edges) {
      const auto from = a.of_unit[e.from], to = a.of_unit[e.to];
      if (from == to) continue;
      if (from == part) ++near[to].used[e.to];
      if (to == part) ++near[from].uses[e.to];
    }
    for (const auto& [flow, units] : a.graph->shared()) {
      std::set<std::size_t> others;
      for (const auto u : units) others.insert(a.of_unit[u]);
      if (others.erase(part) == 0 || others.empty()) continue;
      if (others.size() > kCommon) {
        common.push_back(fmt::format("{} ({} other parts)", flow, others.size()));
        continue;
      }
      for (const auto k : others) near[k].flows.insert(flow);
    }
  }

  [[nodiscard]] std::string formula() const {
    const auto& p = a.parts[part];
    std::string out;
    for (const auto* g : p.gives) {
      out += fmt::format("  G{} {}{}{}{}\n", g->id, g->claim.str(), g->inner ? " kind=impl" : "", g->evidence.empty() ? "" : " ev=" + base::join(g->evidence, ","),
                         g->rely.empty() ? "" : " rely=" + g->rely);
    }
    for (const auto& s : a.support) {
      if (s.part != part) continue;
      std::vector<std::string> by;
      for (const auto& [k, g] : s.by) by.push_back(a.parts[k].block + ":" + g->ref());
      out += fmt::format("  A{} {} <- {}\n", s.need->id, s.need->claim.str(), by.empty() ? std::string(to_string(s.met)) : base::join(by, ", "));
    }
    return out;
  }

  // What another part is to this one, without a line of its code.
  std::string neighbour(std::size_t k, const Near& n) {
    const auto& p = a.parts[k];
    std::vector<std::string> how{state_of(p)};
    int used = 0;
    for (const auto& [_, times] : n.used) used += times;
    if (used > 0) how.push_back(fmt::format("used x{}", used));
    if (!n.uses.empty()) {
      std::vector<std::string> names;
      for (const auto& [u, _] : n.uses) names.push_back(a.graph->units[u].name);
      how.push_back("uses " + base::join(names, ", "));
    }
    how.insert(how.end(), n.flows.begin(), n.flows.end());
    std::string out = fmt::format("- {} [{}]\n", p.id(), base::join(how, "; "));

    std::set<const project::Give*> relied;  // what this part relies on of it
    for (const auto& s : a.support) {
      for (const auto& [from, g] : s.by) {
        if (s.part == part && from == k) relied.insert(g);
        if (s.part == k && from == part) out += fmt::format("  relies on G{}: A{} {}\n", g->id, s.need->id, s.need->claim.str());
      }
    }
    if (n.used.empty()) return out;
    for (const auto* g : p.gives) {
      if (relied.empty() ? !g->inner : relied.contains(g)) out += fmt::format("  G{} {}\n", g->id, g->claim.str());
    }
    std::vector<std::pair<int, std::size_t>> border;
    for (const auto& [u, times] : n.used) border.emplace_back(-times, u);
    std::ranges::sort(border);
    if (border.size() > kBorder) border.resize(kBorder);
    for (const auto& [_, u] : border) {
      const auto comment = p.gives.empty() ? source.comment(u) : std::string();
      out += "  " + source.signature(u) + (comment.empty() ? "" : "  // " + comment) + "\n";
    }
    return out;
  }

  [[nodiscard]] std::string far() const {
    std::set<std::size_t> names;
    for (const auto& [k, _] : near) {
      names.insert(a.parts[k].uses.begin(), a.parts[k].uses.end());
      names.insert(a.parts[k].used_by.begin(), a.parts[k].used_by.end());
    }
    std::set<std::string> blocks;
    for (const auto k : names) {
      if (k != part && !near.contains(k)) blocks.insert(a.parts[k].block);
    }
    for (const auto& [k, _] : near) blocks.erase(a.parts[k].block);
    blocks.erase(a.parts[part].block);
    std::vector<std::string> out;
    for (const auto& id : blocks) {
      if (out.size() == kFar) {
        out.push_back(fmt::format("and {} more", blocks.size() - kFar));
        break;
      }
      out.push_back(id + " (" + a.schema->find(id)->purpose.value + ")");
    }
    return base::join(out, "; ");
  }
};

}  // namespace

Slice slice_of(const Assembly& a, std::size_t part, const SliceOptions& o) {
  Slicer s(a, part);
  const auto& p = a.parts[part];
  Slice out;
  out.text = fmt::format("## part {} [{}] {} functions and types, {} lines\n{}\n", p.id(), state_of(p), p.units.size(), p.lines, p.card->purpose.value);
  if (auto f = s.formula(); !f.empty()) out.text += "### its formula\n" + f;
  if (o.code) {
    out.text += "### code\n" + s.source.code(o.only.empty() ? p.units : o.only);
    std::string others;
    for (const auto u : p.units) {
      if (!o.only.empty() && std::ranges::find(o.only, u) == o.only.end()) others += "  " + s.source.signature(u) + "\n";
    }
    if (!others.empty()) out.text += "### also in this part\n" + others;
  }
  auto fits = [&](const std::string& more) { return o.budget <= 0 || base::estimate_tokens(out.text) + base::estimate_tokens(more) <= static_cast<std::size_t>(o.budget); };

  std::vector<std::pair<int, std::size_t>> order;
  for (const auto& [k, n] : s.near) order.emplace_back(-n.weight(), k);
  std::ranges::sort(order);
  std::string around;
  for (const auto& [_, k] : order) {
    const auto text = s.neighbour(k, s.near.at(k));
    if (fits(around + text)) around += text;
    else out.truncated.push_back(a.parts[k].id());
  }
  if (!around.empty()) out.text += "### the parts around it\n" + around;
  if (!s.common.empty()) out.text += "### touched by many\n" + base::join(s.common, ", ") + "\n";
  if (o.far) {
    if (const auto far = s.far(); !far.empty() && fits(far)) out.text += "### farther away\n" + far + "\n";
  }
  if (!out.truncated.empty()) out.text += "### left out, over the budget\n" + base::join(out.truncated, ", ") + "\n";
  out.tokens = static_cast<int>(base::estimate_tokens(out.text));
  return out;
}

}  // namespace kk::guarantees
