#include "kk/hsgm/cluster.hpp"

#include <fmt/format.h>

#include <map>
#include <set>

#include "kk/base/cluster.hpp"
#include "kk/base/text.hpp"
#include "kk/hsgm/input.hpp"

namespace kk::hsgm {

namespace {

std::string first_word(std::string_view id) {
  auto name = std::string(id.substr(id.rfind('.') == std::string_view::npos ? 0 : id.rfind('.') + 1));
  auto w = name.substr(0, name.find('_'));
  return w.size() >= 3 ? w : std::string();
}

}  // namespace

ClusterProposal propose_clusters(const Input& in, std::string_view group_in) {
  ClusterProposal p;
  p.group = group_in == "root" ? std::string() : std::string(group_in);
  const int depth = p.group.empty() ? 0 : static_cast<int>(base::split(p.group, '.').size());
  std::vector<std::string> kids;
  for (const auto& b : in.snap.blocks) {
    if (b.parent == p.group && b.id != p.group) kids.push_back(b.id);
  }
  p.children = static_cast<int>(kids.size());
  std::map<std::string, int> at;
  for (std::size_t i = 0; i < kids.size(); ++i) at[kids[i]] = static_cast<int>(i);
  // Links between two children (lifted from anywhere inside them): calls, data, events and state 2, use 1.
  std::map<std::pair<int, int>, double> weight;
  for (const auto& l : in.snap.links) {
    auto a = at.find(ancestor_on(l.src_block, depth));
    auto b = at.find(ancestor_on(l.dst_block, depth));
    if (a == at.end() || b == at.end() || a->second == b->second) continue;
    if (!p.group.empty() && !(l.src_block.starts_with(p.group + ".") && l.dst_block.starts_with(p.group + "."))) continue;
    double w = l.kind == "use" ? 1.0 : l.kind == "ref" ? 0.0 : 2.0;
    if (w > 0) weight[{std::min(a->second, b->second), std::max(a->second, b->second)}] += w;
  }
  for (std::size_t i = 0; i < kids.size(); ++i) {
    auto wi = first_word(kids[i]);
    for (std::size_t j = i + 1; j < kids.size() && !wi.empty(); ++j) {
      if (first_word(kids[j]) == wi) weight[{static_cast<int>(i), static_cast<int>(j)}] += 0.5;
    }
  }
  std::vector<base::WeightedEdge> edges;
  for (const auto& [ab, w] : weight) edges.push_back({ab.first, ab.second, w});
  auto community = base::leiden(static_cast<int>(kids.size()), edges);
  std::map<int, std::vector<std::string>> members;
  for (std::size_t i = 0; i < kids.size(); ++i) members[community[i]].push_back(kids[i]);
  int big = 0;
  for (const auto& [c, ms] : members) big += ms.size() >= 2 ? 1 : 0;
  if (big == 0 || (big == 1 && members.size() == 1)) {  // nothing to cut
    p.alone = kids;
    return p;
  }
  std::set<std::string> taken(kids.begin(), kids.end());
  for (const auto& [c, ms] : members) {
    if (ms.size() < 2) {
      p.alone.push_back(ms.front());
      continue;
    }
    std::string name = first_word(ms.front());
    for (const auto& m : ms) {
      if (first_word(m) != name) name.clear();
    }
    if (name.empty()) {  // the most connected child names the sub-group
      double best = -1;
      for (const auto& m : ms) {
        double deg = 0;
        for (const auto& [ab, w] : weight) {
          if (ab.first == at[m] || ab.second == at[m]) deg += w;
        }
        if (deg > best) {
          best = deg;
          name = m.substr(m.rfind('.') == std::string::npos ? 0 : m.rfind('.') + 1);
        }
      }
      name += "_part";
    }
    std::string id = p.group.empty() ? name : p.group + "." + name;
    for (int k = 2; taken.contains(id); ++k) id = fmt::format("{}_{}", p.group.empty() ? name : p.group + "." + name, k);
    taken.insert(id);
    p.groups.emplace_back(id, ms);
  }
  return p;
}

std::string edit_script(const ClusterProposal& p) {
  std::string where = p.group.empty() ? std::string("the top level") : p.group;
  std::string out = fmt::format("# karkas hsgm cluster {}: {} children -> {} groups ({} stay); apply with karkas edit batch\n", where,
                                p.children, p.groups.size(), p.alone.size());
  if (p.groups.empty()) return out + "# nothing to cut: the children do not fall apart into groups\n";
  for (const auto& [id, ms] : p.groups) {
    auto name = id.substr(id.rfind('.') == std::string::npos ? 0 : id.rfind('.') + 1);
    out += fmt::format("add-group {} \"{} and the blocks that work with it\"\n", id, name);
    for (const auto& m : ms) out += fmt::format("move {} {}\n", m, id);
  }
  return out;
}

}  // namespace kk::hsgm
