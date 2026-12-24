#include <doctest/doctest.h>

#include <algorithm>
#include <string>

#include "kk/hsgm/structure.hpp"
#include "kk/test/support.hpp"
#include "support.hpp"

using namespace kk::hsgm;
using kk::hsgm::test::Make;

TEST_CASE("structure: transitive links, a bottleneck, cut points and rank of a small schema") {
  Make m;
  m.block("app", "entry").block("a", "leaf").block("b", "leaf").block("c", "leaf").block("d", "leaf").block("s", "shared");
  m.link("call", "app", "a", "", "f").link("call", "app", "b", "", "f").link("call", "app", "c", "", "f");
  m.link("call", "a", "c", "", "f").link("call", "b", "c", "", "f").link("call", "c", "d", "", "f");
  m.link("use", "a", "s").link("use", "b", "s");
  auto s = structure(m.in);
  CHECK(s.blocks == 6);
  CHECK(s.links == 6);  // use links are not drawn
  REQUIRE(s.transitive.size() == 1);
  CHECK(s.transitive[0].from == "app");
  CHECK(s.transitive[0].to == "c");
  CHECK((s.transitive[0].via == "a" || s.transitive[0].via == "b"));
  CHECK(s.entry == "app");
  REQUIRE(s.dominators.size() == 1);
  CHECK(s.dominators[0].first == "c");
  CHECK(s.dominators[0].second == std::vector<std::string>{"d"});
  CHECK(s.articulation == std::vector<std::string>{"c"});
  CHECK(s.bridges == std::vector<std::pair<std::string, std::string>>{{"c", "d"}});
  REQUIRE(s.rank.size() == 6);
  CHECK(s.rank.back().first == "app");  // nothing depends on the entry
  auto text = to_text(s);
  CHECK(text.find("app -> c") != std::string::npos);
  CHECK(text.find("--- dominators from app") != std::string::npos);
}

TEST_CASE("structure: a schema without links or entry block says so") {
  Make m;
  m.block("a", "leaf").block("b", "leaf");
  auto s = structure(m.in);
  CHECK(s.transitive.empty());
  CHECK(s.entry.empty());
  auto text = to_text(s);
  CHECK(text.find("--- dominators: no entry block") != std::string::npos);
  CHECK(text.find("blocks  none") != std::string::npos);
}

TEST_CASE("structure: wavkit matches golden") {
  test::Wavkit w;
  auto s = structure(w.in);
  CHECK(s.blocks == 13);
  CHECK(kk::test::matches_golden("hsgm/wavkit_structure.txt", to_text(s)));
}
