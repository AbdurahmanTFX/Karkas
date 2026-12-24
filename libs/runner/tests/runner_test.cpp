#include <doctest/doctest.h>
#include <fmt/format.h>

#ifndef _WIN32
#include <sys/resource.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>

#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"
#include "kk/runner/runner.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace std::chrono_literals;

#ifdef _WIN32
// The same commands for cmd.exe (docs/adr/0046).
const char* const kOutErr = "echo out& echo err 1>&2& exit 3";
const char* const kEnv = "set";
const char* const kSlow = "ping -n 30 127.0.0.1 >nul";
const char* const kWarn = "echo /x/a.cpp:1:1: warning: w& exit 2";
const char* const kTwoPieces = "echo one& ping -n 2 127.0.0.1 >nul& echo two 1>&2";
// A program that starts another one, which writes a line about once a second for half a minute.
const char* const kNested = "cmd /c \"for /l %i in (1,1,30) do @(echo beat>>beats.txt& ping -n 2 127.0.0.1 >nul)\"";
constexpr auto kBeat = 1500ms;
#else
const char* const kOutErr = "echo out; echo err 1>&2; exit 3";
const char* const kEnv = "env";
const char* const kSlow = "sleep 30";
const char* const kWarn = "echo '/x/a.cpp:1:1: warning: w'; exit 2";
const char* const kTwoPieces = "echo one; sleep 0.2; echo two 1>&2";
const char* const kNested = "(for i in $(seq 200); do echo beat >> beats.txt; sleep 0.1; done) & wait";
constexpr auto kBeat = 150ms;
#endif

TEST_CASE("runner: runs a process and captures merged output") {
  auto r = runner::run({runner::shell_argv(kOutErr), {}, 10s});
  REQUIRE(r);
  CHECK(r->exit_code == 3);
  CHECK_FALSE(r->timed_out);
  CHECK(core::contains(r->output, "out"));
  CHECK(core::contains(r->output, "err"));
}

TEST_CASE("runner: a command names its programs the way cmd.exe reads them, its arguments stay (ADR 0084)") {
  CHECK(runner::cmd_exe_command("build/app --in=a/b c/d") == "build\\app --in=a/b c/d");
  CHECK(runner::cmd_exe_command("./gradlew test") == ".\\gradlew test");
  CHECK(runner::cmd_exe_command("cmake --build build && build/app/run /quiet") == "cmake --build build && build\\app\\run /quiet");
  CHECK(runner::cmd_exe_command("\"my dir/app\" a/b | out/filter") == "\"my dir/app\" a/b | out\\filter");
  CHECK(runner::cmd_exe_command("npm test") == "npm test");
  CHECK(runner::cmd_exe_command("").empty());
}

#ifdef _WIN32
TEST_CASE("runner: the quotes of a command reach cmd.exe as they are written, those of an argument the program (T-0004)") {
  test::TempDir dir("two words");
  REQUIRE(core::write_file(dir / "say.cmd", "@echo said %1\r\n"));
  const auto say = (dir / "say.cmd").string();
  const auto said = [](const runner::RunOptions& o) {
    const auto r = runner::run(o);
    return r ? fmt::format("{} {}", r->exit_code, core::trim(r->output)) : r.error().message;
  };
  CHECK(said({runner::shell_argv("\"" + say + "\" \"a b\""), {}, 10s}) == "0 said \"a b\"");
  CHECK(said({runner::shell_argv("\"" + say + "\" one && \"" + say + "\" \"two & three\""), {}, 10s}) == "0 said one\r\nsaid \"two & three\"");
  CHECK(said({runner::shell_argv("echo \"two words\""), {}, 10s}) == "0 \"two words\"");
  CHECK(said({{say, "a b"}, {}, 10s}) == "0 said \"a b\"");
  // What follows a quote inside an argument is no command.
  const auto sly = said({{say, "x\" & echo sly"}, {}, 10s});
  CHECK_MESSAGE(sly.find("\nsly") == std::string::npos, sly);
}
#endif

TEST_CASE("runner: secrets never reach child processes (9.5)") {
  ::setenv("ANTHROPIC_API_KEY", "sk-should-not-leak", 1);
  ::setenv("OPENAI_API_KEY", "sk-other", 1);
  ::setenv("GITHUB_TOKEN", "ghp_x", 1);
  auto r = runner::run({runner::shell_argv(kEnv), {}, 10s, {{"KARKAS_PROBE_DIR", "/tmp/p"}, {"MY_SECRET", "x"}}});
  REQUIRE(r);
  CHECK_FALSE(core::contains(r->output, "sk-should-not-leak"));
  CHECK_FALSE(core::contains(r->output, "ANTHROPIC_API_KEY"));
  CHECK_FALSE(core::contains(r->output, "GITHUB_TOKEN"));
  CHECK_FALSE(core::contains(r->output, "MY_SECRET"));
  CHECK(core::contains(r->output, "KARKAS_PROBE_DIR=/tmp/p"));
  CHECK(core::contains(core::to_lower(r->output), "path="));
  ::unsetenv("ANTHROPIC_API_KEY");
  ::unsetenv("OPENAI_API_KEY");
  ::unsetenv("GITHUB_TOKEN");
}

TEST_CASE("runner: a process past its timeout is killed") {
  auto t0 = std::chrono::steady_clock::now();
  auto r = runner::run({runner::shell_argv(kSlow), {}, 300ms});
  REQUIRE(r);
  CHECK(r->timed_out);
  CHECK_FALSE(r->ok());
  CHECK(std::chrono::steady_clock::now() - t0 < 10s);
}

TEST_CASE("runner: what a process past its timeout started ends with it") {
  test::TempDir dir("runner");
  const auto t0 = std::chrono::steady_clock::now();
  const auto r = runner::run({runner::shell_argv(kNested), dir.path(), 4 * kBeat});
  REQUIRE(r);
  CHECK(r->timed_out);
  CHECK(std::chrono::steady_clock::now() - t0 < 4 * kBeat + 3s);  // not only when the last of them has ended
  const auto beats = std::filesystem::file_size(dir / "beats.txt");
  CHECK(beats > 0);
  std::this_thread::sleep_for(3 * kBeat);
  CHECK(std::filesystem::file_size(dir / "beats.txt") == beats);
}

TEST_CASE("runner: what a process leaves behind when it ends by itself goes on") {
  test::TempDir dir("runner");
#ifdef _WIN32
  const char* const leaves = "start /b cmd /c \"ping -n 2 127.0.0.1 >nul& echo done>later.txt\" >nul 2>nul";
#else
  const char* const leaves = "(sleep 0.3; echo done > later.txt) > /dev/null 2>&1 &";
#endif
  const auto r = runner::run({runner::shell_argv(leaves), dir.path(), 10s});
  REQUIRE(r);
  CHECK(r->ok());
  for (int i = 0; i < 100 && !std::filesystem::exists(dir / "later.txt"); ++i) std::this_thread::sleep_for(50ms);
  CHECK(std::filesystem::exists(dir / "later.txt"));
}

#ifndef _WIN32
TEST_CASE("runner: a program starts at once also where very many files may be open, and may open as many") {
  rlimit own{};
  REQUIRE(::getrlimit(RLIMIT_NOFILE, &own) == 0);
  rlimit high = own;
  high.rlim_cur = std::min<rlim_t>(own.rlim_max, 500'000);
  REQUIRE(::setrlimit(RLIMIT_NOFILE, &high) == 0);
  auto quickest = 10'000ms;
  for (int i = 0; i < 5; ++i) {
    const auto r = runner::run({runner::shell_argv("exit 0"), {}, 10s});
    if (r) quickest = std::min(quickest, r->duration);
  }
  const auto asked = runner::run({runner::shell_argv("sleep 0.2; ulimit -Sn; ulimit -Hn"), {}, 10s});
  rlimit after{};
  ::getrlimit(RLIMIT_NOFILE, &after);
  ::setrlimit(RLIMIT_NOFILE, &own);
  CHECK_MESSAGE(quickest < 50ms, quickest.count());
  REQUIRE(asked);
  const auto text = [](rlim_t n) { return n == RLIM_INFINITY ? std::string("unlimited") : std::to_string(n); };
  CHECK(asked->output == text(high.rlim_cur) + "\n" + text(high.rlim_max) + "\n");
  CHECK(after.rlim_cur == high.rlim_cur);
}
#endif

TEST_CASE("runner: build log compression keeps errors only, deduplicated, at most 40 lines") {
  std::string log = "[1/9] Building CXX object x.o\n";
  for (int i = 0; i < 60; ++i) log += "/p/blocks/a/impl/a.cpp:" + std::to_string(i) + ":3: error: 'foo' was not declared\n";
  log += "/p/blocks/a/impl/a.cpp:1:3: error: 'foo' was not declared\n";
  log += "note: something\nwarning: unused\n";
  auto s = runner::compress_build_log(log, "/p");
  auto lines = core::split(s, '\n');
  CHECK(lines.size() == 41);
  CHECK(lines[0] == "blocks/a/impl/a.cpp:0:3: error: 'foo' was not declared");
  CHECK(lines.back() == "... 20 more error lines");
  CHECK_FALSE(core::contains(s, "warning"));
  // A program that still runs cannot be linked again on Windows: the line of the linker that says so is kept (ADR 0084).
  CHECK(runner::compress_build_log("ld.exe: cannot open output file game.exe: Permission denied\ncollect2.exe: error: ld returned 1 exit status\n", "/p") ==
        "ld.exe: cannot open output file game.exe: Permission denied\ncollect2.exe: error: ld returned 1 exit status");
}

TEST_CASE("runner: warning compression keeps compiler warnings only, deduplicated, paths relative to the root") {
  std::string log = "[1/3] Building CXX object x.o\n"
                    "/p/source/Engine.cpp:744:9: warning: unused variable 'x' [-Wunused-variable]\n"
                    "/p/source/Engine.cpp:744:9: warning: unused variable 'x' [-Wunused-variable]\n"
                    "/p/source/Engine.cpp:30:1: error: 'y' was not declared\n"
                    "warning: unused\n";
  auto w = runner::compress_build_warnings(log, "/p");
  CHECK(w == "source/Engine.cpp:744:9: warning: unused variable 'x' [-Wunused-variable]");
  auto r = runner::build_command(kWarn, std::filesystem::temp_directory_path(),
                                 std::chrono::seconds(10));
  REQUIRE(r);
  CHECK_FALSE(r->ok);
  CHECK(r->warnings == "/x/a.cpp:1:1: warning: w");
  CHECK(core::contains(r->summary, "exit 2"));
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
  auto s = runner::compress_build_log(log, "/p");
  auto lines = core::split(s, '\n');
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
  auto blocks = runner::parse_ctest_output(out, "/p");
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
  auto text = runner::summarize(blocks);
  CHECK(core::contains(text, "tests stream.ring contract 2/3 unit 4/4"));
  // A REQUIRE that failed names its place, not the whole line.
  out = core::replace_all(out, ": ERROR: CHECK(", ": FATAL ERROR: REQUIRE(");
  CHECK(runner::parse_ctest_output(out, "/p")[1].failures == ring.failures);
}

#ifdef _WIN32
TEST_CASE("runner: paths of the project are relative in the errors on Windows, with either slash (ADR 0084)") {
  const std::filesystem::path root = "C:\\my p";
  CHECK(runner::compress_build_log("C:/my p/blocks/a/a.cpp:1:3: error: x\r\n", root) == "blocks/a/a.cpp:1:3: error: x");
  CHECK(runner::compress_build_log("C:\\my p\\a.cpp:1:3: error: x\r\n", root) == "a.cpp:1:3: error: x");
  CHECK(runner::compress_build_warnings("C:/my p/a.cpp:1:3: warning: x\r\n", root) == "a.cpp:1:3: warning: x");
}
#endif

TEST_CASE("runner: an inherited environment can drop named variables") {
  ::setenv("KK_TEST_DROP", "drop-me", 1);
  ::setenv("KK_TEST_KEEP", "keep-me", 1);
  runner::RunOptions o;
  o.argv = runner::shell_argv(kEnv);
  o.timeout = 10s;
  o.clean_env = false;
  o.unset_env = {"KK_TEST_DROP"};
  o.env = {{"KK_TEST_KEEP", "override"}};
  auto r = runner::run(o);
  REQUIRE(r);
  CHECK_FALSE(core::contains(r->output, "drop-me"));
  CHECK(core::contains(r->output, "KK_TEST_KEEP=override"));
  CHECK_FALSE(core::contains(r->output, "keep-me"));
  CHECK(core::contains(core::to_lower(r->output), "path="));
#ifndef _WIN32
  // Without a shell between them: the program finds one value, the given one.
  runner::RunOptions plain{{"env"}, {}, 10s, {{"KK_TEST_KEEP", "override"}}, false};
  r = runner::run(plain);
  REQUIRE(r);
  CHECK(core::contains(r->output, "KK_TEST_DROP=drop-me"));
  CHECK(core::contains(r->output, "KK_TEST_KEEP=override"));
  CHECK_FALSE(core::contains(r->output, "keep-me"));
#endif
  ::unsetenv("KK_TEST_DROP");
  ::unsetenv("KK_TEST_KEEP");
}

TEST_CASE("runner: the output reaches on_output as it comes and is kept as well (ADR 0037)") {
  std::string streamed;
  int pieces = 0;
  runner::RunOptions ro{runner::shell_argv(kTwoPieces), {}, 10s};
  ro.on_output = [&](std::string_view s) {
    streamed += s;
    ++pieces;
  };
  auto r = runner::run(ro);
  REQUIRE(r);
  CHECK(r->ok());
  CHECK(streamed == r->output);
  CHECK(core::contains(streamed, "one"));
  CHECK(core::contains(streamed, "two"));
  CHECK(pieces >= 2);  // "one" came before "two" was written
  std::string built;
  auto b = runner::build_command("echo building", {}, 10s, [&](std::string_view s) { built += s; });
  REQUIRE(b);
  CHECK(b->ok);
  CHECK(core::contains(built, "building"));
}

TEST_CASE("runner: a failed build names what did not build and every error, not only the first forty lines (ADR 0085)") {
  std::string log = "FAILED: [code=1] CMakeFiles/level.dir/blocks/level/impl/level.cpp.o \n/usr/bin/c++ -c level.cpp\n"
                    "/p/blocks/level/impl/level.cpp:1:10: fatal error: level.hpp: No such file or directory\n"
                    "FAILED: libphysics.a physics.map \n"
                    "/p/blocks/physics/impl/physics.cpp:4:1: error: 'x' was not declared\n"
                    "FAILED: [code=1] player_tests \nplayer.cpp:(.text+0x9): undefined reference to `physics::move(int)'\n";
  CHECK(runner::failed_outputs(log) ==
        std::vector<std::string>{"CMakeFiles/level.dir/blocks/level/impl/level.cpp.o", "libphysics.a", "physics.map", "player_tests"});
  CHECK(runner::failed_outputs("[1/2] Building\n").empty());
  for (int i = 0; i < 60; ++i) log += "/p/blocks/a/impl/a.cpp:" + std::to_string(i) + ":3: error: e\n";
  const auto errors = runner::build_errors(log, "/p");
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
  const auto blocks = kk::runner::parse_ctest_output(out, "/p");
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(8));
  REQUIRE(blocks.size() == 1);
  CHECK(blocks[0].unit.total == 1);
  CHECK(blocks[0].failures == std::vector<std::string>{"unit: jumps (blocks/game/tests/unit/a.cpp:0)", "unit: jumps (blocks/game/tests/unit/a.cpp:1)",
                                                       "unit: jumps (blocks/game/tests/unit/a.cpp:2)"});
}
