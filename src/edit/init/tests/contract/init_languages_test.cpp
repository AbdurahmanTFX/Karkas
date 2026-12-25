#include <doctest/doctest.h>

#include <filesystem>

#include "kk/base/text.hpp"
#include "kk/edit/init.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("polyglot: init writes the languages it finds, the C++ build lines only for C++") {
  test::TempDir d;
  auto root = d.path() / "hypr";
  test::write(root / "a.sh", "echo a\n");
  test::write(root / "b.sh", "echo b\n");
  test::write(root / "conf.lua", "x = 1\n");
  test::write(root / "build" / "gen.py", "print(1)\n");  // a build tree does not count
  auto r = edit::init_project(root);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->existing_code);
  auto project = test::read(root / "project.ksl");
  CHECK(base::contains(project, "lang    bash lua\n"));
  CHECK_FALSE(base::contains(project, "cmake-ninja"));
  CHECK_FALSE(std::filesystem::exists(root / "cmake" / "user.cmake"));
}
