#pragma once
#include <imgui.h>

#include <cstdint>
#include <map>
#include <string>

#include "kk/analysis/snapshot.hpp"

namespace kk::gui {

// A color per block: siblings get well-separated hues (shifted per parent), the same in the
// tree, on block backgrounds and on the links that start at the block.
class BlockColors {
 public:
  ImVec4 get(const analysis::Snapshot& s, std::uint64_t serial, const std::string& id);

 private:
  std::map<std::string, ImVec4> cache_;
  std::uint64_t serial_ = ~0ULL;
  unsigned colors_ = 0;
};

}  // namespace kk::gui
