#include <doctest/doctest.h>

#include <filesystem>

#include "kk/code/analyzer.hpp"
#include "kk/code/drift.hpp"
#include "kk/code/import.hpp"
#include "kk/code/init.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/index/index.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("polyglot: init writes the languages it finds, the C++ build lines only for C++") {
  test::TempDir d;
  auto root = d.path() / "hypr";
  test::write(root / "a.sh", "echo a\n");
  test::write(root / "b.sh", "echo b\n");
  test::write(root / "conf.lua", "x = 1\n");
  test::write(root / "build" / "gen.py", "print(1)\n");  // a build tree does not count
  auto r = code::init_project(root);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->existing_code);
  auto project = test::read(root / "project.ksl");
  CHECK(core::contains(project, "lang    bash lua\n"));
  CHECK_FALSE(core::contains(project, "cmake-ninja"));
  CHECK_FALSE(std::filesystem::exists(root / "cmake" / "user.cmake"));
}
