#pragma once
// cluster (ADR 0060): how the children of a group would split into sub-groups by how they use each other
// (Leiden over the links lifted to the children), as an edit script for `karkas edit batch`.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/hsgm/input.hpp"

namespace kk::hsgm {

struct ClusterProposal {
  std::string group;  // "" = the top level
  int children = 0;
  std::vector<std::pair<std::string, std::vector<std::string>>> groups;  // new sub-group id → children moved into it
  std::vector<std::string> alone;                                         // children that stay where they are
};

ClusterProposal propose_clusters(const Input& in, std::string_view group);
// "add-group <id> <purpose>" and "move <child> <id>" lines with a header comment; only comments when
// nothing would change.
std::string edit_script(const ClusterProposal& p);

}  // namespace kk::hsgm
