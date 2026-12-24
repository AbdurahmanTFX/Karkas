#include "pager.hpp"

#include <algorithm>

namespace pager {

Page page(const std::vector<Item>& items, const std::optional<Key>& after, int size) {
  const auto first = after ? std::upper_bound(items.begin(), items.end(), *after, [](const Key& key, const Item& item) { return key < item.key; })
                           : items.begin();
  const auto last = first + std::min<std::ptrdiff_t>(items.end() - first, std::clamp(size, 1, kMost));
  Page out{{first, last}, std::nullopt};
  if (last != items.end()) out.next = out.items.back().key;
  return out;
}

}  // namespace pager
