#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "search_index.hpp"

namespace {

using Ids = std::vector<std::string>;

search_index::SearchIndex<std::string> notes() {
  search_index::SearchIndex<std::string> s;
  s.add("1", "Bread and butter");
  s.add("2", "Butter, bread, Butter!");
  s.add("3", "Ёжик нёс Яблоко (bread-crumbs)");
  return s;
}

}  // namespace

TEST_CASE("search_index.G1 every word of the query is in what is found") {
  const auto s = notes();
  CHECK(s.find("and bread") == Ids{"1"});
  CHECK(s.find("bread and jam").empty());
  CHECK(s.find("crumbs bread") == Ids{"3"});
  search_index::SearchIndex<int> numbered;  // an id of any type
  numbered.add(70, "tea");
  numbered.add(20, "tea");
  CHECK(numbered.find("tea") == std::vector{70, 20});
}

TEST_CASE("search_index.G1 the last word may be unfinished") {
  const auto s = notes();
  CHECK(s.find("bread cr") == Ids{"3"});
  CHECK(s.find("brea and").empty());
  CHECK(s.find("read").empty());
  auto t = notes();
  t.add("4", "breadth");
  CHECK(t.find("bread and") == Ids{"1"});
  CHECK(t.find("bread") == Ids{"1", "2", "3", "4"});
}

TEST_CASE("search_index.G1 case and signs around the words do not count") {
  const auto s = notes();
  CHECK(s.find(" AND... ") == Ids{"1"});
  CHECK(s.find("ёЖИК, яблоко") == Ids{"3"});
  CHECK(s.find("ЁЖ") == Ids{"3"});
}

TEST_CASE("search_index.G1 a query without words finds nothing") {
  CHECK(notes().find("").empty());
  CHECK(notes().find(" ?! ").empty());
}

TEST_CASE("search_index.G2 the text that holds the words more often comes first") {
  auto s = notes();
  CHECK(s.find("bread butter") == Ids{"2", "1"});
  CHECK(s.find("butter") == Ids{"2", "1"});
  s.add("4", "bread bread bread");
  CHECK(s.find("b") == Ids{"2", "4", "1", "3"});
}

TEST_CASE("search_index.G2 among equals the one added first") {
  auto s = notes();
  s.add("0", "bread");
  CHECK(s.find("bread") == Ids{"1", "2", "3", "0"});
  s.add("1", "bread");  // added anew
  CHECK(s.find("bread") == Ids{"2", "3", "0", "1"});
}

TEST_CASE("search_index.G3 a text that was removed is not found") {
  auto s = notes();
  CHECK(s.remove("2"));
  CHECK_FALSE(s.remove("2"));
  CHECK(s.find("butter") == Ids{"1"});
}

TEST_CASE("search_index.G3 a text that was replaced is found by its new words only") {
  auto s = notes();
  s.add("1", "Tea");
  CHECK(s.find("and").empty());
  CHECK(s.find("tea") == Ids{"1"});
  CHECK(s.find("butter") == Ids{"2"});
}
