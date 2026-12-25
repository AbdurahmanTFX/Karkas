#include "description.hpp"

#include <doctest/doctest.h>

#include <string>
#include <vector>

using namespace kk::gui;
using Lines = std::vector<std::string>;

TEST_CASE("description: what is typed line by line becomes what is looked for") {
  Description d;
  CHECK_FALSE(d.wanted().described());
  d.words = "  keeps pages  ";
  d.functions = {"put(key, value)", " ", "get(key)", ""};
  d.filter.language = "python";
  const auto w = d.wanted();
  CHECK(w.words == "keeps pages");
  CHECK(w.functions == Lines{"put(key, value)", "get(key)"});
  CHECK(w.gives.empty());
  CHECK(w.filter.language == "python");
  d.clear();
  CHECK_FALSE(d.wanted().described());
  CHECK(d.wanted().filter.language == "python");
  CHECK(d.functions == Lines{""});
}

TEST_CASE("description: a guarantee ticked beside its block goes in before the line one types in, and out again") {
  Description d;
  d.gives = {"nothing is lost", ""};
  d.need("cache.G3", true);
  d.need("cache.G3", true);
  CHECK(d.gives == Lines{"nothing is lost", "cache.G3", ""});
  CHECK(d.needs("cache.G3"));
  CHECK_FALSE(d.needs("cache.G1"));
  d.need("cache.G3", false);
  CHECK(d.gives == Lines{"nothing is lost", ""});
}

TEST_CASE("description: an emptied line stays while one types, and there is always one to type in") {
  Lines lines = {"put", "", "get"};
  tidy(lines, true);
  CHECK(lines == Lines{"put", "", "get", ""});
  tidy(lines, false);
  CHECK(lines == Lines{"put", "get", ""});
  lines.clear();
  tidy(lines, true);
  CHECK(lines == Lines{""});
}
