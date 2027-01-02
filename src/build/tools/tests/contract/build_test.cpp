#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/build/runner.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace std::chrono_literals;

namespace {

#ifdef _WIN32
// The same commands for cmd.exe (docs/adr/0046).
const char* const kWarn = "echo /x/a.cpp:1:1: warning: w& exit 2";
const char* const kTalks = "for /l %i in (1,1,4) do @(echo step %i& ping -n 2 127.0.0.1 >nul)";
const char* const kHangs = "echo begin& ping -n 30 127.0.0.1 >nul";
#else
const char* const kWarn = "echo '/x/a.cpp:1:1: warning: w'; exit 2";
const char* const kTalks = "for i in 1 2 3 4 5 6 7 8; do echo step $i; sleep 0.3; done";
const char* const kHangs = "echo begin; sleep 30";
#endif
const build::Patience kPatience{2s, {}};  // more than between two steps, less than all of them

#ifndef _WIN32
// A build folder with tests ctest can run: "<block>/<kind>" and what each does.
void ctest_folder(const test::TempDir& d, const std::vector<std::pair<std::string, std::string>>& tests) {
  std::string cmake;
  for (const auto& [name, command] : tests) {
    const auto block = name.substr(0, name.find('/'));
    cmake += "add_test(" + name + " \"sh\" \"-c\" \"" + command + "\")\nset_tests_properties(" + name + " PROPERTIES LABELS \"" + block + "\")\n";
  }
  test::write(d / "build/CTestTestfile.cmake", cmake);
}
#endif

}  // namespace

TEST_CASE("runner: build log compression keeps errors only, deduplicated, at most 40 lines") {
  std::string log = "[1/9] Building CXX object x.o\n";
  for (int i = 0; i < 60; ++i) log += "/p/blocks/a/impl/a.cpp:" + std::to_string(i) + ":3: error: 'foo' was not declared\n";
  log += "/p/blocks/a/impl/a.cpp:1:3: error: 'foo' was not declared\n";
  log += "note: something\nwarning: unused\n";
  auto s = build::compress_build_log(log, "/p");
  auto lines = base::split(s, '\n');
  CHECK(lines.size() == 41);
  CHECK(lines[0] == "blocks/a/impl/a.cpp:0:3: error: 'foo' was not declared");
  CHECK(lines.back() == "... 20 more error lines");
  CHECK_FALSE(base::contains(s, "warning"));
  // A program that still runs cannot be linked again on Windows: the line of the linker that says so is kept (ADR 0084).
  CHECK(build::compress_build_log("ld.exe: cannot open output file game.exe: Permission denied\ncollect2.exe: error: ld returned 1 exit status\n", "/p") ==
        "ld.exe: cannot open output file game.exe: Permission denied\ncollect2.exe: error: ld returned 1 exit status");
  // Of a function that is there twice the linker says which one; "ld returned 1" alone does not help.
  CHECK(build::compress_build_log("/usr/bin/ld: b.o: in function `f()':\nb.cpp:(.text+0x0): multiple definition of `f()'; a.o:a.cpp:(.text+0x0): first defined here\n"
                                  "collect2: error: ld returned 1 exit status\n", "/p") ==
        "b.cpp:(.text+0x0): multiple definition of `f()'; a.o:a.cpp:(.text+0x0): first defined here\ncollect2: error: ld returned 1 exit status");
}

TEST_CASE("runner: warning compression keeps compiler warnings only, deduplicated, paths relative to the root") {
  std::string log = "[1/3] Building CXX object x.o\n"
                    "/p/source/Engine.cpp:744:9: warning: unused variable 'x' [-Wunused-variable]\n"
                    "/p/source/Engine.cpp:744:9: warning: unused variable 'x' [-Wunused-variable]\n"
                    "/p/source/Engine.cpp:30:1: error: 'y' was not declared\n"
                    "warning: unused\n";
  auto w = build::compress_build_warnings(log, "/p");
  CHECK(w == "source/Engine.cpp:744:9: warning: unused variable 'x' [-Wunused-variable]");
  auto r = build::build_command(kWarn, std::filesystem::temp_directory_path(), {});
  REQUIRE(r);
  CHECK_FALSE(r->ok);
  CHECK(r->warnings == "/x/a.cpp:1:1: warning: w");
  CHECK(base::contains(r->summary, "exit 2"));
}

TEST_CASE("runner: a CMake error keeps its message, not only where it was raised") {
  std::string log =
      "-- Configuring done\n"
      "CMake Error at CMakeLists.txt:149 (add_executable):\n"
      "  No SOURCES given to target: sim_pickups_tests\n"
      "\n"
      "\n"
      "CMake Error at /p/CMakeLists.txt:213 (add_executable):\n"
      "  Cannot find source file:\n"
      "\n"
      "    blocks/view/hud/tests/unit/x.cpp\n"
      "-- Generating done\n";
  auto s = build::compress_build_log(log, "/p");
  auto lines = base::split(s, '\n');
  REQUIRE(lines.size() == 2);
  CHECK(lines[0] == "CMake Error at CMakeLists.txt:149 (add_executable): No SOURCES given to target: sim_pickups_tests");
  CHECK(lines[1] == "CMake Error at CMakeLists.txt:213 (add_executable): Cannot find source file: blocks/view/hud/tests/unit/x.cpp");
}

TEST_CASE("runner: ctest -V output is parsed into per-block counts and failures") {
  std::string out = R"(test 1
    Start 1: stream.ring/contract

1: Test command: /b/stream_ring_tests "-sf=*?tests?contract?*"
1: [doctest] doctest version is "2.4.12"
1: ===============================================================================
1: /p/blocks/stream/ring/tests/contract/ring_contract.cpp:20:
1: TEST CASE:  never loses or duplicates frames, including at wraparound
1:
1: /p/blocks/stream/ring/tests/contract/ring_contract.cpp:31: ERROR: CHECK( got == sent ) is NOT correct!
1:   values: CHECK( 37 == 0 )
1:
1: [doctest] test cases: 3 | 2 passed | 1 failed | 0 skipped
1/3 Test #1: stream.ring/contract .............***Failed    0.01 sec
test 2
    Start 2: stream.ring/unit
2: [doctest] test cases: 4 | 4 passed | 0 failed | 0 skipped
2/3 Test #2: stream.ring/unit .................   Passed    0.01 sec
test 3
    Start 3: dsp/integration
3: Could not find executable /b/dsp_integration
3/3 Test #3: dsp/integration ..................***Not Run   0.00 sec
)";
  auto blocks = build::parse_ctest_output(out, "/p");
  REQUIRE(blocks.size() == 2);
  const auto& dsp = blocks[0];
  CHECK(dsp.block == "dsp");
  CHECK(dsp.build_failed);
  CHECK(dsp.integration.total == 1);
  CHECK(dsp.integration.pass == 0);
  const auto& ring = blocks[1];
  CHECK(ring.contract.pass == 2);
  CHECK(ring.contract.total == 3);
  CHECK(ring.unit.pass == 4);
  REQUIRE(ring.failures.size() == 1);
  CHECK(ring.failures[0] ==
        "contract: never loses or duplicates frames, including at wraparound (blocks/stream/ring/tests/contract/ring_contract.cpp:31)");
  auto text = build::summarize(blocks);
  CHECK(base::contains(text, "tests stream.ring contract 2/3 unit 4/4"));
  // A REQUIRE that failed names its place, not the whole line.
  out = base::replace_all(out, ": ERROR: CHECK(", ": FATAL ERROR: REQUIRE(");
  CHECK(build::parse_ctest_output(out, "/p")[1].failures == ring.failures);
}

#ifdef _WIN32
TEST_CASE("runner: paths of the project are relative in the errors on Windows, with either slash (ADR 0084)") {
  const std::filesystem::path root = "C:\\my p";
  CHECK(build::compress_build_log("C:/my p/blocks/a/a.cpp:1:3: error: x\r\n", root) == "blocks/a/a.cpp:1:3: error: x");
  CHECK(build::compress_build_log("C:\\my p\\a.cpp:1:3: error: x\r\n", root) == "a.cpp:1:3: error: x");
  CHECK(build::compress_build_warnings("C:/my p/a.cpp:1:3: warning: x\r\n", root) == "a.cpp:1:3: warning: x");
}
#endif

TEST_CASE("runner: a failed build names what did not build and every error, not only the first forty lines (ADR 0085)") {
  std::string log = "FAILED: [code=1] CMakeFiles/level.dir/blocks/level/impl/level.cpp.o \n/usr/bin/c++ -c level.cpp\n"
                    "/p/blocks/level/impl/level.cpp:1:10: fatal error: level.hpp: No such file or directory\n"
                    "FAILED: libphysics.a physics.map \n"
                    "/p/blocks/physics/impl/physics.cpp:4:1: error: 'x' was not declared\n"
                    "FAILED: [code=1] player_tests \nplayer.cpp:(.text+0x9): undefined reference to `physics::move(int)'\n";
  CHECK(build::failed_outputs(log) ==
        std::vector<std::string>{"CMakeFiles/level.dir/blocks/level/impl/level.cpp.o", "libphysics.a", "physics.map", "player_tests"});
  CHECK(build::failed_outputs("[1/2] Building\n").empty());
  for (int i = 0; i < 60; ++i) log += "/p/blocks/a/impl/a.cpp:" + std::to_string(i) + ":3: error: e\n";
  const auto errors = build::build_errors(log, "/p");
  CHECK(errors.size() == 63);
  CHECK(errors.front() == "blocks/level/impl/level.cpp:1:10: fatal error: level.hpp: No such file or directory");
}

TEST_CASE("ctest: a test that prints a failure for every step of a long loop is read in seconds (ADR 0085)") {
  std::string out = "    Start 1: game/unit\n1: TEST CASE:  jumps\n";
  for (int i = 0; i < 100000; ++i) {
    out += "1: /p/blocks/game/tests/unit/a.cpp:" + std::to_string(i % 3) + ": ERROR: CHECK( a == b ) is NOT correct!\n1:   values: CHECK( 1 == 2 )\n1: \n";
  }
  out += "1: [doctest] test cases:      1 |     0 passed |      1 failed | 0 skipped\n1/1 Test #1: game/unit ......***Failed    0.31 sec\n";
  const auto t0 = std::chrono::steady_clock::now();
  const auto blocks = kk::build::parse_ctest_output(out, "/p");
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(8));
  REQUIRE(blocks.size() == 1);
  CHECK(blocks[0].unit.total == 1);
  CHECK(blocks[0].failures == std::vector<std::string>{"unit: jumps (blocks/game/tests/unit/a.cpp:0)", "unit: jumps (blocks/game/tests/unit/a.cpp:1)",
                                                       "unit: jumps (blocks/game/tests/unit/a.cpp:2)"});
}

TEST_CASE("runner: the output of a build command of the project reaches on_output (ADR 0037)") {
  std::string built;
  auto b = build::build_command("echo building", {}, {}, [&](std::string_view s) { built += s; });
  REQUIRE(b);
  CHECK(b->ok);
  CHECK(base::contains(built, "building"));
}

TEST_CASE("runner: a build that goes on writing takes as long as it needs, one that is silent is ended and says so (ADR 0100)") {
  const auto here = std::filesystem::temp_directory_path();
  auto b = build::build_command(kTalks, here, kPatience);
  REQUIRE(b);
  CHECK_MESSAGE(b->ok, b->summary);
  CHECK(b->cut.empty());
  CHECK(b->duration > 2s);
  b = build::build_command(kHangs, here, {1s, {}});
  REQUIRE(b);
  CHECK_FALSE(b->ok);
  CHECK(b->cut == "it wrote nothing for 1 s");
  CHECK_MESSAGE(base::contains(b->summary, "it wrote nothing for 1 s"), b->summary);  // for a model it is the error of the build
  b = build::build_command(kHangs, here, {30s, [] { return true; }});
  REQUIRE(b);
  CHECK_FALSE(b->ok);
  CHECK(b->cut == "it was stopped");
  CHECK_MESSAGE(base::contains(b->summary, "it was stopped"), b->summary);
}

#ifndef _WIN32  // no shell for the tests of the folder there
TEST_CASE("ctest: a test that hangs fails by name, the tests after it run all the same (ADR 0100)") {
  test::TempDir d("ctest");
  ctest_folder(d, {{"a/contract", "echo fine"}, {"b/unit", "echo begin; sleep 30"}, {"c/unit", "echo fine"}, {"d/unit", "exit 1"}, {"e/unit", "sleep 30"}});
  const auto t0 = std::chrono::steady_clock::now();
  const auto t = build::test({d.path(), {}, {}, {1s, {}}, {}, {}});
  REQUIRE(t);
  CHECK(std::chrono::steady_clock::now() - t0 < 20s);
  CHECK_FALSE(t->ok);
  CHECK(t->cut.empty());  // every test has an answer
  REQUIRE(t->blocks.size() == 5);
  CHECK(t->blocks[0].contract.pass == 1);
  CHECK(t->blocks[0].failures.empty());
  CHECK(t->blocks[1].failures == std::vector<std::string>{"unit: b/unit (hangs: it wrote nothing for 1 s)"});
  CHECK(t->blocks[2].unit.pass == 1);
  CHECK(t->blocks[2].unit.total == 1);
  CHECK(t->blocks[3].failures == std::vector<std::string>{"unit: d/unit (no doctest summary: crash or missing executable)"});
  CHECK(t->blocks[4].failures == std::vector<std::string>{"unit: e/unit (hangs: it wrote nothing for 1 s)"});  // the last one, too
  CHECK_MESSAGE(base::contains(t->text, "b/unit (hangs"), t->text);
}

TEST_CASE("ctest: a program of tests that hangs behind its last test has failed, too (ADR 0100)") {
  test::TempDir d("ctest");
  ctest_folder(d, {{"a/unit", "echo '[doctest] test cases: 2 | 2 passed | 0 failed | 0 skipped'; sleep 30"}});
  const auto t = build::test({d.path(), {}, {}, {1s, {}}, {}, {}});
  REQUIRE(t);
  CHECK_FALSE(t->ok);
  REQUIRE(t->blocks.size() == 1);
  CHECK(t->blocks[0].unit.pass == 2);
  CHECK(t->blocks[0].unit.total == 3);
  CHECK(t->blocks[0].failures == std::vector<std::string>{"unit: a/unit (hangs: it wrote nothing for 1 s)"});
}

TEST_CASE("ctest: only the tests of the blocks asked for go on behind one that hangs (ADR 0100)") {
  test::TempDir d("ctest");
  ctest_folder(d, {{"x/unit", "exit 1"}, {"a/contract", "sleep 30"}, {"x/contract", "exit 1"}, {"a/unit", "echo fine"}});
  const auto t = build::test({d.path(), {}, {"a"}, {1s, {}}, {}, {}});
  REQUIRE(t);
  REQUIRE(t->blocks.size() == 1);
  CHECK(t->blocks[0].block == "a");
  CHECK(t->blocks[0].contract.pass == 0);
  CHECK(t->blocks[0].unit.pass == 1);
  CHECK(t->blocks[0].failures.size() == 1);
}

TEST_CASE("ctest: a run its caller stops says so, the test it was at did not fail (ADR 0100)") {
  test::TempDir d("ctest");
  ctest_folder(d, {{"a/unit", "echo fine"}, {"b/unit", "echo begin > begun; sleep 30"}, {"c/unit", "echo fine"}});
  const auto t = build::test({d.path(), {}, {}, {30s, [&] { return std::filesystem::exists(d / "build/begun"); }}, {}, {}});
  REQUIRE(t);
  CHECK_FALSE(t->ok);
  CHECK(t->cut == "it was stopped");
  REQUIRE(t->blocks.size() == 1);
  CHECK(t->blocks[0].block == "a");
  CHECK(t->blocks[0].failures.empty());
  CHECK_MESSAGE(base::contains(t->text, "not finished: it was stopped"), t->text);
}

TEST_CASE("ctest: a test may take longer than ctest itself allows (ADR 0100)") {
  test::TempDir d("ctest");
  ctest_folder(d, {{"a/unit", "echo fine"}});
  const auto t = build::test({d.path(), {}, {}, {}, {}, {}});
  REQUIRE(t);
  CHECK(t->ok);
  CHECK_MESSAGE(base::contains(t->log, "Test timeout computed to be: 10000000"), t->log);  // 1500 s when nobody says anything
}
#endif
