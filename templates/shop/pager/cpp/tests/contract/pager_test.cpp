#include <doctest/doctest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "pager.hpp"

namespace {

struct Item {
  std::string key, value;
};

const std::string& key(const Item& item) { return item.key; }

std::vector<Item> list(const std::string& keys) {
  std::vector<Item> out;
  for (const char c : keys) out.push_back({std::string(1, c), std::string("value of ") + c});
  return out;
}

std::string keys(const pager::Page<Item, std::string>& p) {
  std::string out;
  for (const auto& item : p.items) out += item.key;
  return out;
}

}  // namespace

TEST_CASE("pager.G1 page after page brings every item once") {
  const auto items = list("abcdefg");
  std::string all;
  std::optional<std::string> after;
  do {
    const auto p = pager::page(items, key, after, 3);
    all += keys(p) + "|";
    after = p.next;
  } while (after);
  CHECK(all == "abc|def|g|");
  CHECK(pager::page(items, key, "a", 1).items[0].value == "value of b");
  const auto square = [](int n) { return n * n; };  // any type, sorted by anything
  CHECK(pager::page(std::vector{1, 2, 3, 4}, square, 4, 1).items == std::vector{3});
  CHECK(pager::page(std::vector{1, 2, 3, 4}, square, 4, 1).next == 9);
  CHECK(keys(pager::page(items, &Item::key, "e", 3)) == "fg");  // a field alone is a key as well
}

TEST_CASE("pager.G1 the last page says that it is the last") {
  CHECK(pager::page(list("abcd"), key, {}, 3).next == "c");
  CHECK_FALSE(pager::page(list("abc"), key, {}, 3).next);
  CHECK_FALSE(pager::page(list(""), key, {}, 3).next);
  CHECK(keys(pager::page(list("abc"), key, "c", 3)) == "");
}

TEST_CASE("pager.G2 an item that comes or goes earlier moves nothing") {
  const auto first = pager::page(list("bcdefg"), key, {}, 3);
  CHECK(keys(first) == "bcd");
  CHECK(keys(pager::page(list("abcdefg"), key, first.next, 3)) == "efg");
  CHECK(keys(pager::page(list("defg"), key, first.next, 3)) == "efg");
}

TEST_CASE("pager.G2 the item a page ended with may be gone") {
  CHECK(keys(pager::page(list("abcefg"), key, "d", 3)) == "efg");
}

TEST_CASE("pager.G3 a page never holds more than the limit") {
  std::vector<Item> many;
  for (int i = 1000; i < 1300; ++i) many.push_back({std::to_string(i), ""});
  CHECK(pager::page(many, key, {}, 100000).items.size() == 100);
  CHECK(pager::page(many, key, {}, 100).items.size() == 100);
  CHECK(pager::page(many, key, {}, 99).items.size() == 99);
  CHECK(pager::page(many, key, {}, 0).items.size() == 1);
  CHECK(pager::page(many, key, {}, -5).items.size() == 1);
}
