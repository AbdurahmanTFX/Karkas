// Fewer and cheaper runs per ticket (docs/adr/0026): a feature planned in one decision, a worker
// that goes on in its run after Auto approves its card diff, constants and declarations written by
// the program, prompts that do not name the block (one cached prefix per role).
#include <doctest/doctest.h>

#include <fmt/format.h>

#include "kk/agents/api_edit.hpp"
#include "kk/agents/changes.hpp"
#include "kk/agents/engine.hpp"
#include "kk/core/pins.hpp"
#include "kk/core/remarks.hpp"
#include "kk/core/text.hpp"
#include "kk/index/hash.hpp"
#include "kk/index/code_files.hpp"
#include "kk/index/state.hpp"
#include "kk/test/support.hpp"
#include "scripted.hpp"

using namespace kk;
using json = nlohmann::json;

TEST_CASE("economy: KSL types map to C++") {
  CHECK(agents::cxx_type("vector<Line>") == "std::vector<Line>");
  CHECK(agents::cxx_type("optional<Kind>") == "std::optional<Kind>");
  CHECK(agents::cxx_type("string") == "std::string");
  CHECK(agents::cxx_type("std::string") == "std::string");
  CHECK(agents::cxx_type("span<const Frame>") == "std::span<const Frame>");
}
