#include "answer.hpp"

#include <doctest/doctest.h>

#include <string>
#include <vector>

using namespace kk;
using namespace kk::gui;

TEST_CASE("answer: a description as the arguments of karkas shop ask") {
  shop::Wanted w{.words = "-1 is a page too", .functions = {"put(key)"}, .gives = {"cache.G3", "--nothing is lost"}, .filter = {"data", "python", "sqlite"}};
  CHECK(ask_args(w, true) == std::vector<std::string>{"shop", "ask", "--json", "--function=put(key)", "--gives=cache.G3", "--gives=--nothing is lost", "--topic=data", "--lang=python",
                                                      "--base=sqlite", "--ru", "--", "-1 is a page too"});
  CHECK(ask_args({.words = "a cache"}, false) == std::vector<std::string>{"shop", "ask", "--json", "--", "a cache"});
}

TEST_CASE("answer: the blocks a model named, what is missing, or why there is no answer") {
  const auto a = answer_from(R"({"blocks":[{"block":"cache","base":"sqlite","why":"keeps pages","lacks":"no network"},{"block":"pager","base":"","why":"by page","lacks":""}],"missing":"","model":"m","cost":0.01})");
  CHECK(a.error.empty());
  CHECK(a.given.blocks.size() == 2);
  REQUIRE(a.about("cache") != nullptr);
  CHECK(a.about("cache")->base == "sqlite");
  CHECK(a.about("undo") == nullptr);
  CHECK(answer_from(R"({"blocks":[],"missing":"prints labels"})").given.missing == "prints labels");
  CHECK(answer_from("what?").error == "what?");
}
