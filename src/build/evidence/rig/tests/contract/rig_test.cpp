// The tests of a project one at a time, in a copy of it (docs/adr/0095). Real builds of a few lines each.
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/build/rig.hpp"
#include "kk/project/config.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using base::contains;

namespace fs = std::filesystem;

namespace {

constexpr const char* kCMake = R"(cmake_minimum_required(VERSION 3.20)
project(toy LANGUAGES CXX)
enable_testing()
add_library(ring STATIC src/ring.cpp)
foreach(t push pop)
  add_executable(${t} tests/${t}.cpp)
  target_link_libraries(${t} PRIVATE ring)
  add_test(NAME ${t} COMMAND ${t})
endforeach()
add_test(NAME "an odd (name), with [signs] + more" COMMAND push)
)";

void small_project(const fs::path& root) {
  test::write(root / "CMakeLists.txt", kCMake);
  test::write(root / "src/ring.cpp", "int push(int n) {\n  if (n > 9) return 0;\n  return n + 1;\n}\nint pop(int n) {\n  return n - 1;\n}\nint idle() {\n  return 7;\n}\n");
  test::write(root / "tests/push.cpp", "int push(int);\nint main() { return push(1) == 2 ? 0 : 1; }\n");
  test::write(root / "tests/pop.cpp", "int pop(int);\nint main() { return pop(1) == 1 ? 0 : 1; }\n");
}

std::unique_ptr<build::IRig> open(const fs::path& root, const project::Config& cfg = {}) {
  auto r = build::make_rig(root, cfg);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  return std::move(*r);
}

void built(build::IRig& rig, const std::vector<std::string>& tests = {}) {
  const auto b = rig.build(tests);
  REQUIRE_MESSAGE(b, (b ? "" : b.error().str()));
  REQUIRE_MESSAGE(b->ok, b->log);
}

build::TestRan ran(build::IRig& rig, const std::string& test, bool lines = false) {
  const auto r = rig.run(test, lines);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  return *r;
}

// The lines that ran; `brace`: the end of a function, which some compilers count and others do not.
std::string lines_of(const build::TestRan& r, const std::string& file, int brace = 0) {
  std::vector<std::string> out;
  for (const int n : r.lines.contains(file) ? r.lines.at(file) : std::vector<int>{}) {
    if (n != brace) out.push_back(std::to_string(n));
  }
  return base::join(out, " ");
}

}  // namespace

TEST_CASE("rig: each test of a CMake project says whether it passes and which lines it runs") {
  test::TempDir dir("rig");
  small_project(dir.path());
  auto rig = open(dir.path());
  built(*rig);
  const auto tests = rig->tests();
  REQUIRE_MESSAGE(tests, (tests ? "" : tests.error().str()));
  CHECK(*tests == std::vector<std::string>{"push", "pop", "an odd (name), with [signs] + more"});

  const auto push = ran(*rig, "push", true);
  CHECK(push.passed);
  REQUIRE(push.lines.contains("src/ring.cpp"));
  CHECK(lines_of(push, "src/ring.cpp", 4) == "1 2 3");
  CHECK(push.lines.contains("tests/push.cpp"));
  CHECK_FALSE(push.lines.contains("tests/pop.cpp"));
  const auto pop = ran(*rig, "pop", true);
  CHECK_FALSE(pop.passed);
  CHECK(lines_of(pop, "src/ring.cpp", 7) == "5 6");  // nothing is left of the run before
  CHECK(ran(*rig, "an odd (name), with [signs] + more").passed);
  CHECK(ran(*rig, "push").lines.empty());  // they were not asked for
  CHECK_FALSE(rig->run("no such test"));

  // All of it happened in the copy.
  CHECK_FALSE(fs::exists(dir / "build"));
  for (const auto& e : fs::directory_iterator(dir.path())) {
    const auto name = e.path().filename().string();
    CHECK_MESSAGE((name == "CMakeLists.txt" || name == "src" || name == "tests" || name == ".karkas"), name);
  }
}

TEST_CASE("rig: a change in the copy is built and undone, a change of the project comes over") {
  test::TempDir dir("rig");
  small_project(dir.path());
  auto rig = open(dir.path());
  built(*rig);
  const auto before = test::read(dir / "src/ring.cpp");
  test::write(rig->tree() / "src/ring.cpp", base::replace_all(before, "n + 1", "n + 2"));
  built(*rig, {"push"});
  CHECK_FALSE(ran(*rig, "push").passed);
  test::write(rig->tree() / "src/ring.cpp", "int push(int n) { return m; }\n");
  const auto broken = rig->build({"push"});
  REQUIRE(broken);
  CHECK_FALSE(broken->ok);
  CHECK(contains(broken->summary, "src/ring.cpp"));
  REQUIRE(rig->sync());
  built(*rig, {"push"});
  CHECK(ran(*rig, "push").passed);
  CHECK(test::read(dir / "src/ring.cpp") == before);

  test::write(dir / "src/ring.cpp", base::replace_all(before, "n - 1", "n"));
  fs::remove(dir / "tests/push.cpp");
  test::write(dir / "CMakeLists.txt", base::replace_all(base::replace_all(kCMake, "foreach(t push pop)", "foreach(t pop)"), "COMMAND push", "COMMAND pop"));
  REQUIRE(rig->sync());
  CHECK_FALSE(fs::exists(rig->tree() / "tests/push.cpp"));
  built(*rig);
  CHECK(ran(*rig, "pop").passed);
  CHECK_FALSE(rig->run("push"));
}

TEST_CASE("rig: what git ignores is not copied") {
  test::TempDir dir("rig");
  small_project(dir.path());
  test::write(dir / ".karkas/cache/old.bin", "x");
  test::write(dir / "build/ring.o", "x");
  auto rig = open(dir.path());
  CHECK(fs::exists(rig->tree() / "src/ring.cpp"));
  CHECK_FALSE(fs::exists(rig->tree() / "build"));  // the build folder of the project, also without git
  CHECK_FALSE(fs::exists(rig->tree() / ".karkas"));
}

TEST_CASE("rig: a project of another kind says how its tests are listed and run") {
  test::TempDir dir("rig");
  test::write(dir / "tests.txt", "adds\nfails\n\n");
  test::write(dir / "app.py", "one\ntwo\nthree\n");
  test::write(dir / "run.sh", "printf 'SF:app.py\\nDA:1,1\\nDA:2,0\\nDA:3,4\\nend_of_record\\n' > \"$2\"\ntest \"$1\" = adds\n");
  project::Config cfg;
  CHECK_FALSE(build::make_rig(dir.path(), cfg));  // nothing says how
  const auto e = build::make_rig(dir.path(), cfg);
  CHECK(contains(e.error().message, "list_command"));
  cfg.evidence.list_command = "cat tests.txt";
  cfg.evidence.coverage_command = "sh run.sh {test} {out}";
  auto rig = open(dir.path(), cfg);
  built(*rig);  // there is nothing to build
  CHECK(*rig->tests() == std::vector<std::string>{"adds", "fails"});
  const auto adds = ran(*rig, "adds", true);
  CHECK(adds.passed);
  CHECK(lines_of(adds, "app.py") == "1 3");
  CHECK_FALSE(ran(*rig, "fails", true).passed);
}

TEST_CASE("rig: imported C code with a Makefile has to say how its tests run") {
  test::TempDir d{"makefile"};
  test::write(d / "project.ksl", "@project own\nlang cpp\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose runs\nkind entry\nthread main\nfiles src/main.c\n");
  test::write(d / "src/main.c", "int main(void) { return 0; }\n");
  const auto r = build::make_rig(d.path(), {});
  REQUIRE_FALSE(r);  // Karkas has no build of its own for it to look into
  CHECK(contains(r.error().message, "[evidence] list_command"));
}

TEST_CASE("rig: reports of gcov and lcov") {
  const fs::path tree = fs::temp_directory_path() / "kk-no-such-tree";
  const auto gcov = build::read_gcov("        -:    0:Source:src/a.cpp\n        -:    0:Graph:x.gcno\n        1:    1:int f() {\n    #####:    2:  if (a) b();\n       2*:    3:  c();\n        -:    4:// words: 5: more\n"
                                     "------------------\n_Z1fv:\n        7:    9:}\n------------------\n        -:    0:Source:/usr/include/c++/vector\n        1:    1:x\n        -:    0:Source:" +
                                         (tree / "src/b.cpp").generic_string() + "\n    =====:    3:throw;\n     1024:    4:x\n",
                                     tree);
  REQUIRE(gcov.size() == 2);
  CHECK(gcov.at("src/a.cpp") == std::vector<int>{1, 3, 9});
  CHECK(gcov.at("src/b.cpp") == std::vector<int>{4});
  const auto lcov = build::read_lcov("TN:x\nSF:" + (tree / "lib/a.py").generic_string() + "\nFN:1,f\nDA:4,1\nDA:5,0\nend_of_record\nSF:/elsewhere/b.py\nDA:1,1\nend_of_record\nSF:lib/a.py\nDA:2,9\nend_of_record\n", tree);
  REQUIRE(lcov.size() == 1);
  CHECK(lcov.at("lib/a.py") == std::vector<int>{2, 4});
  // The line of a function runs when the file is loaded; the function says itself whether it was called.
  const auto calls = build::read_lcov("SF:lib/b.js\nFN:1,never\nFN:2,twice\nFN:3,5,pair\nFN:3,(a, b) => a\nFN:9,again\nFN:12,again\nFNDA:0,never\nFNDA:2,twice\nFNDA:1,pair\nFNDA:0,(a, b) => a\nFNDA:0,again\nFNDA:4,again\n"
                                      "DA:1,1\nDA:2,3\nDA:3,1\nDA:7,1\nDA:9,1\nDA:12,5\nend_of_record\nSF:lib/c.js\nDA:1,1\nend_of_record\n", tree);
  CHECK(calls.at("lib/b.js") == std::vector<int>{2, 3, 7, 12});
  CHECK(calls.at("lib/c.js") == std::vector<int>{1});
}

TEST_CASE("rig: the scripts a test is made of") {
  test::TempDir dir("rig");
  small_project(dir.path());
  test::write(dir / "tests/cli/help.sh", "test 1 = 1\n");
  test::write(dir / "CMakeLists.txt", std::string(kCMake) + "add_test(NAME help COMMAND sh ${CMAKE_SOURCE_DIR}/tests/cli/help.sh --all)\n"
                                                           "add_test(NAME near COMMAND sh cli/help.sh WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/tests)\n");
  auto rig = open(dir.path());
  built(*rig);
  REQUIRE(rig->tests());
  CHECK(rig->files_of("help") == std::vector<std::string>{"tests/cli/help.sh"});
  CHECK(rig->files_of("near") == std::vector<std::string>{"tests/cli/help.sh"});
  CHECK(rig->files_of("push").empty());  // a program of the build
  CHECK(rig->files_of("no such test").empty());
  rig.reset();  // the copy is free for the next one

  project::Config cfg;
  cfg.evidence.list_command = "ls tests/cli/*.sh";
  cfg.evidence.coverage_command = "sh {test} {out}";
  auto named = open(dir.path(), cfg);
  built(*named);
  REQUIRE(named->tests());
  CHECK(named->files_of("tests/cli/help.sh") == std::vector<std::string>{"tests/cli/help.sh"});
}

TEST_CASE("rig: why a test failed, in a few lines") {
  const fs::path tree = "/tmp/copy/tree";
  build::TestRan r;
  for (int i = 0; i < 20; ++i) r.output += "line " + std::to_string(i) + "\n";
  CHECK(contains(build::why_failed(r, tree), "line 19"));  // nothing in it looks like the reason: its end
  CHECK_FALSE(contains(build::why_failed(r, tree), "line 5\n"));
  r.output += "/tmp/copy/tree/src/a.cpp:3: ERROR: CHECK( 1 == 2 )\n  values: 1 == 2\n";
  for (int i = 20; i < 60; ++i) r.output += "line " + std::to_string(i) + "\n";
  const auto why = build::why_failed(r, tree);
  CHECK(why.starts_with("src/a.cpp:3: ERROR: CHECK( 1 == 2 )\nvalues: 1 == 2\n"));
  CHECK_FALSE(contains(why, "line 59"));
  r.timed_out = true;
  CHECK(contains(build::why_failed(r, tree), "did not end"));
}

TEST_CASE("rig: the cases of a test program that Karkas builds are tests of their own") {
  test::TempDir dir("rig");
  test::write(dir / "project.ksl", "@project toy\nlang cpp\nstd c++20\n");
  test::write(dir / "blocks/ring/block.ksl", "@block ring\npurpose a ring\nkind    leaf\nthread  any\nfn      push(n) -> int\n");
  test::write(dir / "blocks/ring/api/ring.hpp", "#pragma once\nint push(int n);\n");
  test::write(dir / "blocks/ring/impl/ring.cpp", "#include \"ring.hpp\"\nint push(int n) {\n  if (n < 0) {\n    return 0;\n  }\n  return n + 1;\n}\n");
  test::write(dir / "blocks/ring/tests/contract/ring_test.cpp",
              "#include <doctest/doctest.h>\n#include \"ring.hpp\"\nTEST_CASE(\"ring: adds, one\") { CHECK(push(1) == 2); }\nTEST_CASE(\"ring: nothing below zero\") { CHECK(push(-1) == 1); }\n");
  test::write(dir / "blocks/ring/tests/unit/ring_unit.cpp", "#include <doctest/doctest.h>\n#include \"ring.hpp\"\nTEST_CASE(\"ring: inside\") { CHECK(push(2) == 3); }\n");
  auto rig = open(dir.path());
  built(*rig);
  const auto tests = rig->tests();
  REQUIRE_MESSAGE(tests, (tests ? "" : tests.error().str()));
  // One program holds both kinds of tests, each of its cases is listed once.
  CHECK(base::join(*tests, " | ") == "ring/contract: ring: adds, one | ring/contract: ring: nothing below zero | ring/unit: ring: inside");
  const auto adds = ran(*rig, (*tests)[0], true);
  CHECK(adds.passed);
  CHECK(lines_of(adds, "blocks/ring/impl/ring.cpp", 7) == "2 3 6");
  const auto zero = ran(*rig, (*tests)[1], true);
  CHECK_FALSE(zero.passed);
  CHECK(contains(zero.output, "push(-1) == 1"));
  CHECK(lines_of(zero, "blocks/ring/impl/ring.cpp", 7) == "2 3 4");
  CHECK_FALSE(fs::exists(dir / "CMakeLists.txt"));  // written in the copy only
}
