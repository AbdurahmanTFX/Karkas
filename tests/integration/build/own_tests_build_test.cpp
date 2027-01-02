// The tests of a project outside C/C++ run as one command: what failed is told to the block it belongs to (docs/adr/0092).
#include <doctest/doctest.h>

#include "kk/base/text.hpp"
#include "kk/build/repair.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"
#include "kk/test/project_setup.hpp"

using namespace kk;
using namespace kk::test;

TEST_CASE("own tests: a failing test of another block is no failure of the block asked about (ADR 0092)") {
  Site g;
  write(g.d / "blocks/app/tests/unit/app.test.js", "");
  write(g.d / "blocks/gallery/tests/unit/gallery.test.js", "");
#ifdef _WIN32
  g.cfg.test_command = "echo test at blocks/app/tests/unit/app.test.js:1:1& echo x the whole page& exit 1";
#else
  g.cfg.test_command = "echo 'test at blocks/app/tests/unit/app.test.js:1:1'; echo 'x the whole page'; exit 1";
#endif
  build::TestService svc(g.d.path(), g.cfg);
  auto gallery = svc.build_and_test({"gallery"});
  REQUIRE(gallery);
  CHECK(gallery->ok);
  CHECK_MESSAGE(base::contains(gallery->text, "the tests of gallery pass, others fail\nfailed, of other blocks: app (unit: app.test.js: the whole page)"), gallery->text);
  auto app = svc.build_and_test({"app"});
  REQUIRE(app);
  CHECK_FALSE(app->ok);
  CHECK_FALSE(build::block_ok(*app, "app"));
  CHECK(build::block_ok(*app, "gallery"));
  auto all = svc.check_project();
  REQUIRE(all);
  CHECK_FALSE(all->ok);
  // What failed before a ticket is told apart by its name.
  auto s = project::load_schema(g.d.path());
  REQUIRE(s);
  CHECK(build::regressions(*s, build::baseline_of(*all), *all).empty());
  build::TestRun good;
  good.build_ok = good.ok = true;
  const auto news = build::regressions(*s, build::baseline_of(good), *all);
  REQUIRE(news.size() == 1);
  CHECK(news[0].block == "app");
}

TEST_CASE("own tests: a test no target compiles is named, one that checks nothing is known (ADR 0123)") {
  // for-birthday: its tests lay in the folders, CMakeLists.txt had one add_test, md5sum of a file, and "all tests pass".
  TempDir d{"left_out"};
  write(d / "project.ksl", "@project own\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  for (const std::string id : {"door", "wall"}) {
    write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose p\nkind leaf\nthread any\nfn " + id + "() -> int\n");
    write(d / ("blocks/" + id + "/api/" + id + ".hpp"), "#pragma once\nint " + id + "();\n");
    write(d / ("blocks/" + id + "/impl/" + id + ".cpp"), "int " + id + "() { return 1; }\n");
    write(d / ("blocks/" + id + "/tests/contract/" + id + "_test.cpp"), "int " + id + "();\nint main() { return " + id + "() - 1; }\n");
  }
  const std::string head = "cmake_minimum_required(VERSION 3.20)\nproject(own CXX)\nenable_testing()\nadd_library(rooms blocks/door/impl/door.cpp blocks/wall/impl/wall.cpp)\n"
                           "add_test(NAME sum COMMAND ${CMAKE_COMMAND} -E md5sum ${CMAKE_SOURCE_DIR}/CMakeLists.txt)\n";
  write(d / "CMakeLists.txt", head);
  project::Config cfg;
  build::TestService svc(d.path(), cfg);
  auto none = svc.check_project();
  REQUIRE(none);
  CHECK_MESSAGE(none->ok, none->text);
  CHECK(none->tests_left_out == std::vector<std::string>{"blocks/door/tests/contract/door_test.cpp", "blocks/wall/tests/contract/wall_test.cpp"});
  write(d / "CMakeLists.txt", head + "add_executable(door_test blocks/door/tests/contract/door_test.cpp)\ntarget_link_libraries(door_test rooms)\nadd_test(NAME door COMMAND door_test)\n");
  auto one = svc.check_project();
  REQUIRE(one);
  CHECK(one->tests_left_out == std::vector<std::string>{"blocks/wall/tests/contract/wall_test.cpp"});
#ifndef _WIN32
  cfg.test_command = "sh run_tests.sh";  // it may compile them itself: nobody knows
  write(d / "run_tests.sh", "true\n");
  auto unknown = svc.check_project();
  REQUIRE(unknown);
  CHECK(unknown->tests_left_out.empty());
#endif
}

TEST_CASE("own tests: a test file that checks nothing (ADR 0123)") {
  for (const char* text : {"TEST_CASE(\"a\") { CHECK(two() == 2); }", "TEST_CASE(\"a\") { REQUIRE(x); }", "TEST(A, b) { EXPECT_EQ(1, one()); }", "TEST(A, b) { ASSERT_TRUE(ok()); }",
                           "int main() { assert(two() == 2); }", "def test_a():\n    assert two() == 2\n", "test('a', () => { expect(two()).toBe(2); });",
                           "int main() { return two() - 2; }", "func TestA(t *testing.T) { if two() != 2 { t.Fatal(\"no\") } }", "fn a() { assert_eq!(two(), 2); }",
                           "def test_a\n  assert_equal 2, two\nend", "def test_a\n  refute one\nend", "test('a', t => { t.is(two(), 2); });", "ok(two() === 2);", "it 'adds' do\n  two.should eq 2\nend",
                           "test 'a', ->\n  t.deepEqual two(), 2"}) {
    CHECK_MESSAGE(build::checks_something(text), text);
  }
  for (const char* text : {"TEST_CASE(\"a\") { run(); }", "TEST_CASE(\"a\") {\n  run();  // CHECK(two() == 2) comes later\n}", "/* CHECK(1);\n REQUIRE(2); */\nTEST_CASE(\"check (it)\") { run(); }",
                           "def test_a():\n    # assert two() == 2\n    run()\n", "int main() { run(); return 0; }", ""}) {
    CHECK_FALSE_MESSAGE(build::checks_something(text), text);
  }
}
