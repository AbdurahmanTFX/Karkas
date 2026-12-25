#include "kk/gui/block_colors.hpp"

#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "kk/analysis/snapshot.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/theme.hpp"
#include "kk/project/schema.hpp"

namespace kk::gui {

ImVec4 BlockColors::get(const analysis::Snapshot& s, std::uint64_t serial, const std::string& id) {
  if (serial != serial_ || colors_ != theme::version()) {
    cache_.clear();
    serial_ = serial;
    colors_ = theme::version();
  }
  auto it = cache_.find(id);
  if (it != cache_.end()) return it->second;
  std::string parent = project::parent_id(id);
  static const std::vector<std::string> none;
  const auto* pb = parent.empty() ? nullptr : s.block(parent);
  const auto& kids = parent.empty() ? s.top_level : (pb != nullptr ? pb->children : none);
  std::size_t idx = 0;
  for (std::size_t i = 0; i < kids.size(); ++i) {
    if (kids[i] == id) idx = i;
  }
  std::size_t shift = parent.empty() ? 0 : static_cast<std::size_t>(base::fnv1a64(parent) % 7);
  return cache_[id] = palette_color(idx + shift);
}

}  // namespace kk::gui
