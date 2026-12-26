#pragma once
// Gives a long sorted list out in pages that stay right while the list changes: the next page begins behind a key, not at a number.
#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <type_traits>
#include <vector>

namespace pager {

inline constexpr int kMost = 100;  // items on a page

template <class Item, class Key>
struct Page {
  std::vector<Item> items;
  std::optional<Key> next;  // `after` of the next page; nothing: this is the last one
};

template <class KeyOf, class Item>
using KeyFor = std::remove_cvref_t<std::invoke_result_t<const KeyOf&, const Item&>>;

// `items` sorted by key(item), small to large, another key for every item. `after`: the `next` of the page before, nothing for the first.
// Item: any type that can be copied. key: a function or a field, &Note::number; what it gives may be of any type that has `<`.
template <class Item, class KeyOf>
Page<Item, KeyFor<KeyOf, Item>> page(const std::vector<Item>& items, const KeyOf& key, const std::optional<KeyFor<KeyOf, Item>>& after, int size) {
  const auto behind = [&key](const KeyFor<KeyOf, Item>& a, const Item& item) { return a < std::invoke(key, item); };
  const auto first = after ? std::upper_bound(items.begin(), items.end(), *after, behind) : items.begin();
  const auto last = first + std::min<std::ptrdiff_t>(items.end() - first, std::clamp(size, 1, kMost));
  Page<Item, KeyFor<KeyOf, Item>> out{{first, last}, std::nullopt};
  if (last != items.end()) out.next = std::invoke(key, out.items.back());
  return out;
}

}  // namespace pager
