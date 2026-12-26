#include "node_look.hpp"

#include <doctest/doctest.h>

using namespace kk::gui;

TEST_CASE("library look: a choice of many is looked up by letters of its name, in every alphabet, or of its id") {
  const Options all = {{"cpp", "C/C++"}, {"games", "Игры"}, {"javascript", "JavaScript"}, {"work", "Работа и события"}};
  const auto ids = [&](const std::string& typed) {
    std::string out;
    for (const auto& [id, name] : matching(all, typed)) out += id + " ";
    return out;
  };
  CHECK(ids("") == "cpp games javascript work ");
  CHECK(ids("  ") == "cpp games javascript work ");
  CHECK(ids("java") == "javascript ");
  CHECK(ids("SCRIPT ") == "javascript ");
  CHECK(ids("игр") == "games ");
  CHECK(ids("СОБЫТ") == "work ");
  CHECK(ids("cpp") == "cpp ");
  CHECK(ids("c++") == "cpp ");
  CHECK(ids("rust").empty());
}
