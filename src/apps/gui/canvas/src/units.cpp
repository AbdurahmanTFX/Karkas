#include "units.hpp"

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

#include "kk/analysis/snapshot.hpp"
#include "kk/base/graph.hpp"
#include "kk/project/schema.hpp"

namespace kk::gui {

void Units::refresh(const Model& m, bool show_use, bool direct_only) {
  const bool same_model = serial_ == m.serial && snap_ == m.snap.get() && units_.size() == m.graph.nodes.size();
  if (same_model && show_use_ == show_use && direct_only_ == direct_only) return;
  if (!same_model) {
    units_.clear();
    unit_of_.clear();
    for (const auto& n : m.graph.nodes) units_.insert(n.id);
    serial_ = m.serial;
    snap_ = m.snap.get();
  }
  show_use_ = show_use;
  direct_only_ = direct_only;
  transitive_.clear();
  if (direct_only) find_transitive(m);
  find_used_ports(m);
}

const std::string& Units::of(const std::string& id) {
  if (auto it = unit_of_.find(id); it != unit_of_.end()) return it->second;
  std::string u;
  for (std::string x = id; !x.empty(); x = project::parent_id(x)) {
    if (units_.contains(x)) {
      u = x;
      break;
    }
  }
  return unit_of_.emplace(id, std::move(u)).first->second;
}

void Units::find_transitive(const Model& m) {
  std::vector<std::string> names(units_.begin(), units_.end());
  std::sort(names.begin(), names.end());
  std::map<std::string, int> at;
  for (std::size_t i = 0; i < names.size(); ++i) at[names[i]] = static_cast<int>(i);
  std::vector<std::pair<int, int>> edges;
  for (const auto& l : m.snap->links) {
    if (l.kind == "use" && !show_use_) continue;
    const auto& a = of(l.src_block);
    const auto& b = of(l.dst_block);
    if (a.empty() || b.empty() || a == b) continue;
    edges.emplace_back(at[a], at[b]);
  }
  for (const auto& [a, b] : base::transitive_edges(base::make_digraph(static_cast<int>(names.size()), edges))) {
    transitive_.emplace(names[static_cast<std::size_t>(a)], names[static_cast<std::size_t>(b)]);
  }
}

void Units::find_used_ports(const Model& m) {
  port_used_.clear();
  for (const auto& l : m.snap->links) {
    if (l.kind == "use" && !show_use_) continue;
    const auto& a = of(l.src_block);
    const auto& b = of(l.dst_block);
    if (a.empty() || b.empty() || a == b || hidden(a, b)) continue;
    if (l.kind == "data" || l.kind == "event") {
      if (a == l.src_block) port_used_.insert(a + ":" + l.src_port);
      if (b == l.dst_block) port_used_.insert(b + ":" + l.dst_port);
    } else if (l.kind == "call" && b == l.dst_block) {
      port_used_.insert(b + ":" + l.dst_port);
    }
  }
}

}  // namespace kk::gui
