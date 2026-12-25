// Fewer and cheaper runs per ticket (docs/adr/0026): a feature planned in one decision, a worker
// that goes on in its run after Auto approves its card diff, constants and declarations written by
// the program, prompts that do not name the block (one cached prefix per role).
#include <doctest/doctest.h>

#include <fmt/format.h>

#include "kk/edit/api_edit.hpp"

using namespace kk;

TEST_CASE("economy: KSL types map to C++") {
  CHECK(edit::cxx_type("vector<Line>") == "std::vector<Line>");
  CHECK(edit::cxx_type("optional<Kind>") == "std::optional<Kind>");
  CHECK(edit::cxx_type("string") == "std::string");
  CHECK(edit::cxx_type("std::string") == "std::string");
  CHECK(edit::cxx_type("span<const Frame>") == "std::span<const Frame>");
}
