#include "kk/agents/advice.hpp"

#include <doctest/doctest.h>

#include <string>

using namespace kk;

TEST_CASE("advice: what one program writes the other reads (ADR 0103)") {
  agents::Advised a{.blocks = {{"cache", "sqlite", "keeps \"pages\"\nover a restart", "no network"}, {"pager", "", "by page", ""}}, .missing = "", .model = "a model", .tokens = {}, .cost = 0.0125};
  const auto line = agents::to_json(a);
  CHECK(line.find('\n') == std::string::npos);
  const auto r = agents::read_advised(line);
  REQUIRE(r);
  REQUIRE(r->blocks.size() == 2);
  CHECK(r->blocks[0].node == "cache");
  CHECK(r->blocks[0].base == "sqlite");
  CHECK(r->blocks[0].why == a.blocks[0].why);
  CHECK(r->blocks[0].lacks == "no network");
  CHECK(r->blocks[1].base.empty());
  CHECK(r->model == "a model");
  CHECK(r->cost == doctest::Approx(0.0125));

  const auto none = agents::read_advised(agents::to_json({.blocks = {}, .missing = "prints labels", .model = "", .tokens = {}, .cost = 0}));
  REQUIRE(none);
  CHECK(none->blocks.empty());
  CHECK(none->missing == "prints labels");
}

TEST_CASE("advice: another text is no answer, and what a model wrote breaks nothing") {
  for (const char* text : {"", "what?", "[]", "{}", R"({"blocks":"cache"})", R"({"blocks":[)"}) {
    CAPTURE(text);
    CHECK_FALSE(agents::read_advised(text));
  }
  CHECK(agents::read_advised(R"({"blocks":[7,{"why":"x"},{"block":"cache","why":3}],"cost":"much"})")->blocks.size() == 1);
  const auto odd = agents::read_advised(agents::to_json({.blocks = {{"cache", "", "\xff\xfe", ""}}, .missing = "", .model = "", .tokens = {}, .cost = 0}));
  REQUIRE(odd);
  CHECK(odd->blocks.size() == 1);
}
