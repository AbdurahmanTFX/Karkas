#pragma once
// Gives a long sorted list out in pages that stay right while the list changes: the next page begins behind a key, not at a number.
#include <optional>
#include <string>
#include <vector>

namespace pager {

using Key = std::string;  // what the list is sorted by, another one for every item; put the type of your project here
struct Item {             // the same
  Key key;
  std::string value;
};

inline constexpr int kMost = 100;  // items on a page

struct Page {
  std::vector<Item> items;
  std::optional<Key> next;  // `after` of the next page; nothing: this is the last one
};

// `items` sorted by key, small to large. `after`: the `next` of the page before, nothing for the first page.
Page page(const std::vector<Item>& items, const std::optional<Key>& after, int size);

}  // namespace pager
