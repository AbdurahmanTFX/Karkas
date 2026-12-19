#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>

#include "kk/core/text.hpp"
#include "kk/runner/process.hpp"
#include "kk/runner/runner.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace std::chrono_literals;
#ifdef _WIN32
// The same commands for cmd.exe (docs/adr/0046).
const char* const kWarn = "echo /x/a.cpp:1:1: warning: w& exit 2";
#else
const char* const kWarn = "echo '/x/a.cpp:1:1: warning: w'; exit 2";
#endif

TEST_CASE("runner: a command names its programs the way cmd.exe reads them, its arguments stay (ADR 0084)") {
  CHECK(runner::cmd_exe_command("build/app --in=a/b c/d") == "build\\app --in=a/b c/d");
  CHECK(runner::cmd_exe_command("./gradlew test") == ".\\gradlew test");
  CHECK(runner::cmd_exe_command("cmake --build build && build/app/run /quiet") == "cmake --build build && build\\app\\run /quiet");
  CHECK(runner::cmd_exe_command("\"my dir/app\" a/b | out/filter") == "\"my dir/app\" a/b | out\\filter");
  CHECK(runner::cmd_exe_command("npm test") == "npm test");
  CHECK(runner::cmd_exe_command("").empty());
}
