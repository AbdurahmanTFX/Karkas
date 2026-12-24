#include <doctest/doctest.h>

#include <algorithm>

#include "pager.hpp"

namespace {

std::vector<pager::Item> list(const std::string& keys) {
  std::vector<pager::Item> out;
  for (const char c : keys) out.push_back({std::string(1, c), std::string("value of ") + c});
  return out;
}

std::string keys(const pager::Page& p) {
  std::string out;
  for (const auto& item : p.items) out += item.key;
  return out;
}

}  // namespace

TEST_CASE("pager.G1 page after page brings every item once") {
  const auto items = list("abcdefg");
  std::string all;
  std::optional<pager::Key> after;
  do {
    const auto p = pager::page(items, after, 3);
    all += keys(p) + "|";
    after = p.next;
  } while (after);
  CHECK(all == "abc|def|g|");
  CHECK(pager::page(items, "a", 1).items[0].value == "value of b");
}

TEST_CASE("pager.G1 the last page says that it is the last") {
  CHECK(pager::page(list("abcd"), {}, 3).next == "c");
  CHECK_FALSE(pager::page(list("abc"), {}, 3).next);
  CHECK_FALSE(pager::page({}, {}, 3).next);
  CHECK(keys(pager::page(list("abc"), "c", 3)) == "");
}

TEST_CASE("pager.G2 an item that comes or goes earlier moves nothing") {
  const auto first = pager::page(list("bcdefg"), {}, 3);
  CHECK(keys(first) == "bcd");
  CHECK(keys(pager::page(list("abcdefg"), first.next, 3)) == "efg");
  CHECK(keys(pager::page(list("defg"), first.next, 3)) == "efg");
}

TEST_CASE("pager.G2 the item a page ended with may be gone") {
  CHECK(keys(pager::page(list("abcefg"), "d", 3)) == "efg");
}

TEST_CASE("pager.G3 a page never holds more than the limit") {
  std::vector<pager::Item> many;
  for (int i = 1000; i < 1300; ++i) many.push_back({std::to_string(i), ""});
  CHECK(pager::page(many, {}, 100000).items.size() == 100);
  CHECK(pager::page(many, {}, 100).items.size() == 100);
  CHECK(pager::page(many, {}, 99).items.size() == 99);
  CHECK(pager::page(many, {}, 0).items.size() == 1);
  CHECK(pager::page(many, {}, -5).items.size() == 1);
}
