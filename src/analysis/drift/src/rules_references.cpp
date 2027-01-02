#include "rules.hpp"

#include <algorithm>
#include <fmt/format.h>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/signature.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis::rules {

void references(CodeMap& m, CheckOutput& out) {
  const auto& common = common_call_names();
  const auto shared = [&](const std::string& block) {
    const auto* b = m.schema.find(block);
    return b != nullptr && b->kind == project::BlockKind::Shared;
  };
  std::set<std::pair<std::string, std::string>> unsaid;  // what an entry uses and its card does not say, once each
  std::set<std::pair<std::string, std::string>> linked;  // an entry may read every api/ (5.7), so what its card says is looked up here
  std::set<std::string> shown;
  for (const auto& l : m.links) {
    linked.insert({{l.src_block, l.dst_block}, {l.dst_block, l.src_block}});
    if (l.kind != project::LinkKind::Use) shown.insert({l.src_block, l.dst_block});
  }
  std::set<std::string> handed;  // what blocks of the library work with, their cards say it (docs/adr/0123)
  for (const auto& b : m.schema.blocks) {
    if (const auto from = b.from_shop()) handed.insert(from->takes.begin(), from->takes.end());
  }
  // Is it on the schema? A composition root in C++ makes every leaf and wires them as their cards say: a leaf with a line to another one is.
  const auto said = [&](const CodeFile& f, const std::string& block) {
    if (linked.contains({f.block, block}) || handed.contains(block)) return true;
    const auto* l = project::language_of(f.path);
    return l != nullptr && l->split_interface && (shown.contains(block) || shared(block));
  };
  for (const auto& f : m.facts.files) {
    auto it = m.facts.facts.find(f.path);
    if (it == m.facts.facts.end() || f.block.empty()) continue;
    const auto* owner = m.schema.find(f.block);
    bool entry = owner != nullptr && owner->kind == project::BlockKind::Entry;
    const bool boxed = owner != nullptr && owner->box != project::Box::None;  // nobody has cut it: what it uses is noted, not checked (docs/adr/0124)
    for (const auto& r : it->second.refs) {
      if (r.kind == "include" || r.kind == "import") {
        const bool inc = r.kind == "include";
        auto cands = inc ? m.included(f, r.target, r.system) : m.imported(f, r.target);
        if (cands.empty()) continue;
        // Prefer the own block, then allowed blocks.
        std::stable_sort(cands.begin(), cands.end(), [&](const CodeMap::Target& a, const CodeMap::Target& b) {
          auto rank = [&](const CodeMap::Target& t) { return t.block == f.block ? 0 : (m.allowed[f.block].contains(t.block) ? 1 : 2); };
          return rank(a) < rank(b);
        });
        const auto& t = cands.front();
        out.refs.push_back(ResolvedRef{f.block, f.path, r.line, t.block, t.role, r.kind, t.path});
        if (t.block == f.block || boxed) continue;
        if (t.role == "impl") {
          add(out, "D01", 'E', f.block,
                fmt::format("{0} {1} {3}/ ({2}): {3}/ of another block is never visible", inc ? "includes" : "imports", t.block, r.target, m.schema.project.dirs.impl),
                f.path, r.line);
        } else if (t.role == "api" && f.role == "test" && owner != nullptr && m.makes_data_for(*owner, t.block)) {
          // Real data in a test, not made up: what is wanted of it (docs/adr/0091).
        } else if (t.role == "api" && !entry && !m.allowed[f.block].contains(t.block)) {
          auto as_before = f;  // without the list another block may have been meant, and the list may be an old one
          as_before.build = nullptr;
          const auto guessed = inc && f.build ? m.included(as_before, r.target, r.system) : std::vector<CodeMap::Target>();
          const bool told = std::ranges::any_of(guessed, [&](const CodeMap::Target& g) { return g.block == f.block || m.allowed[f.block].contains(g.block); });
          add(out, "D02", 'E', f.block,
                fmt::format("{} {} api without link{}", inc ? "includes" : "imports", t.block,
                            told ? " (by compile_commands.json: if it is an old one, configure the build again)" : ""),
                f.path, r.line);
        } else if (t.role == "api" && entry && f.role != "test" && !said(f, t.block) && unsaid.emplace(f.block, t.block).second) {
          add(out, "D02", 'W', f.block, fmt::format("uses {}, the card has no link: the schema does not show it", t.block), f.path, r.line);
        }
      } else if (r.kind == "call" && f.role == "impl") {
        if (common.contains(r.target) || m.own_names[f.block].contains(r.target)) continue;
        std::vector<std::string> owners;
        int others = 0;  // that have the name too: which one it is nobody can tell without the types
        bool allowed_owner = false;
        for (const auto& blk : m.owners_of(r.target)) {
          if (blk == f.block || !m.may_mean(r, blk)) continue;
          // A shared block is for everybody: only a call that names its namespace or class is held against the card (T-0013).
          if (m.allowed[f.block].contains(blk) || (shared(blk) && r.scope.empty())) allowed_owner = true;
          if (m.likely_means(r, f, blk)) owners.push_back(blk);
          else ++others;
        }
        if (!owners.empty()) out.refs.push_back(ResolvedRef{f.block, f.path, r.line, owners.front(), "api", "call"});
        if (!entry && !boxed && !allowed_owner && owners.size() == 1 && others == 0) {
          add(out, "D09", 'W', f.block, fmt::format("calls {}() of {} without a {} (heuristic)", r.target, owners[0], shared(owners[0]) ? "use line" : "call link"),
                f.path, r.line);
        }
      }
    }
  }
}

}  // namespace kk::analysis::rules
