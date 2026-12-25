#include <doctest/doctest.h>

#include <string>

#include "kk/project/folders.hpp"
#include "kk/project/model.hpp"

using namespace kk;
using project::in_own_folders;

TEST_CASE("folders: a text about the folders of a block says them as the project calls them (T-0019, ADR 0100)") {
  project::Dirs karkas;  // the folders of this repository
  karkas.blocks = "src";
  karkas.api = "include";
  karkas.impl = "src";
  CHECK(in_own_folders("Write impl/main.cpp, read \"<block>:api/x.hpp\", never tests/contract/ (impl/).", karkas) ==
        "Write src/main.cpp, read \"<block>:include/x.hpp\", never tests/contract/ (src/).");
  CHECK(in_own_folders("blocks/physics/impl/physics.cpp", karkas) == "src/physics/src/physics.cpp");
  CHECK(in_own_folders("../../shared/types/api/types.hpp", karkas) == "../../shared/types/include/types.hpp");
  CHECK(in_own_folders("", karkas).empty());
}

TEST_CASE("folders: the usual names stay where the project has them, and names that only end like one do too (ADR 0100)") {
  const std::string text = "blocks/a/api/a.hpp impl/a.cpp tests/unit/ mocks/ my_impl/ v2.api/x re-tests/ tests/integration/<group>/";
  CHECK(in_own_folders(text, project::Dirs{}) == text);
  project::Dirs own;
  own.blocks = "parts";
  own.api = "include";
  own.impl = "code";
  own.tests = "checks";
  own.mocks = "fakes";
  CHECK(in_own_folders(text, own) == "parts/a/include/a.hpp code/a.cpp checks/unit/ fakes/ my_impl/ v2.api/x re-tests/ tests/integration/<group>/");
}

TEST_CASE("folders: each name is replaced once, and blocks may lie in the root of the project (ADR 0100)") {
  project::Dirs own;
  own.blocks = ".";
  own.api = "impl";
  own.impl = "api";
  CHECK(in_own_folders("blocks/a/api/a.hpp (blocks/a/impl/a.cpp)", own) == "a/impl/a.hpp (a/api/a.cpp)");
}
