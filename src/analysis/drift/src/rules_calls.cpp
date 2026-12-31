#include "rules.hpp"

#include <fmt/format.h>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/drift.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"

namespace kk::analysis::rules {

// Only where both sides have code: a design has its links before its code.
void calls_made(CodeMap& m, CheckOutput& out, bool imported) {
  std::map<std::string, std::set<std::string>> made;  // block -> the names its code calls
  std::map<std::string, std::vector<std::string>> code_of;
  for (const auto& f : m.facts.files) {
    if ((f.role != "impl" && !(imported && f.role == "api")) || f.skeleton || f.block.empty()) continue;  // imported code calls from its headers too
    code_of[f.block].push_back(f.path);
    auto it = m.facts.facts.find(f.path);
    if (it == m.facts.facts.end()) continue;
    for (const auto& r : it->second.refs) {
      if (r.kind == "call") made[f.block].insert(base::to_ident(r.target));
    }
  }
  std::map<std::string, std::set<std::string>> named;  // block -> every identifier of its code outside comments
  for (const auto& l : m.links) {
    // A link through a queue or an adapter (via=) is not made by name.
    if (l.kind != project::LinkKind::Call || l.dst_port.empty() || !l.via.empty()) continue;
    const auto* from = m.schema.find(l.src_block);
    if (from == nullptr || from->external() != imported || !code_of.contains(l.src_block)) continue;
    if (!m.has_api(l.dst_block) && !code_of.contains(l.dst_block)) continue;
    if (made[l.src_block].contains(l.dst_port)) continue;
    auto [it, fresh] = named.try_emplace(l.src_block);
    if (fresh) {  // a function passed as a pointer or a callback is named, not called
      for (const auto& path : code_of[l.src_block]) {
        for (const auto& id : identifiers_outside_comments(base::read_file(m.schema.root / path).value_or(""), path)) it->second.insert(base::to_ident(id));
      }
    }
    if (!it->second.contains(l.dst_port)) {
      const auto* card = m.schema.find(l.declared_in);
      add(out, "D10", 'W', l.src_block, fmt::format("the card calls {}:{}, the code never does", l.dst_block, l.dst_port),
            card == nullptr ? from->file : card->file, l.line);
    }
  }
}

}  // namespace kk::analysis::rules

namespace kk::analysis {

std::vector<project::Issue> imported_calls_missing(const project::Schema& schema, const IndexFacts& facts) {
  CodeMap code(schema, facts);
  CheckOutput out;
  rules::calls_made(code, out, true);
  return std::move(out.issues);
}

}  // namespace kk::analysis
