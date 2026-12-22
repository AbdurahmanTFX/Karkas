#include <doctest/doctest.h>

#include <chrono>
#include <string>
#include <string_view>

#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"

using namespace kk;
using namespace std::chrono_literals;
#ifdef _WIN32
// The same commands for cmd.exe (docs/adr/0046).
const char* const kOutErr = "echo out& echo err 1>&2& exit 3";
const char* const kEnv = "set";
const char* const kSlow = "ping -n 30 127.0.0.1 >nul";
const char* const kTwoPieces = "echo one& ping -n 2 127.0.0.1 >nul& echo two 1>&2";
#else
const char* const kOutErr = "echo out; echo err 1>&2; exit 3";
const char* const kEnv = "env";
const char* const kSlow = "sleep 30";
const char* const kTwoPieces = "echo one; sleep 0.2; echo two 1>&2";
#endif

TEST_CASE("runner: runs a process and captures merged output") {
  auto r = base::run({base::shell_argv(kOutErr), {}, 10s});
  REQUIRE(r);
  CHECK(r->exit_code == 3);
  CHECK_FALSE(r->timed_out);
  CHECK(base::contains(r->output, "out"));
  CHECK(base::contains(r->output, "err"));
}

TEST_CASE("runner: secrets never reach child processes (9.5)") {
  base::set_env("ANTHROPIC_API_KEY", "sk-should-not-leak");
  base::set_env("OPENAI_API_KEY", "sk-other");
  base::set_env("GITHUB_TOKEN", "ghp_x");
  auto r = base::run({base::shell_argv(kEnv), {}, 10s, {{"KARKAS_PROBE_DIR", "/tmp/p"}, {"MY_SECRET", "x"}}});
  REQUIRE(r);
  CHECK_FALSE(base::contains(r->output, "sk-should-not-leak"));
  CHECK_FALSE(base::contains(r->output, "ANTHROPIC_API_KEY"));
  CHECK_FALSE(base::contains(r->output, "GITHUB_TOKEN"));
  CHECK_FALSE(base::contains(r->output, "MY_SECRET"));
  CHECK(base::contains(r->output, "KARKAS_PROBE_DIR=/tmp/p"));
  CHECK(base::contains(base::to_lower(r->output), "path="));
  base::unset_env("ANTHROPIC_API_KEY");
  base::unset_env("OPENAI_API_KEY");
  base::unset_env("GITHUB_TOKEN");
}

TEST_CASE("runner: a process past its timeout is killed") {
  auto t0 = std::chrono::steady_clock::now();
  auto r = base::run({base::shell_argv(kSlow), {}, 300ms});
  REQUIRE(r);
  CHECK(r->timed_out);
  CHECK_FALSE(r->ok());
  CHECK(std::chrono::steady_clock::now() - t0 < 10s);
}

TEST_CASE("runner: an inherited environment can drop named variables") {
  base::set_env("KK_TEST_DROP", "drop-me");
  base::set_env("KK_TEST_KEEP", "keep-me");
  base::RunOptions o;
  o.argv = base::shell_argv(kEnv);
  o.timeout = 10s;
  o.clean_env = false;
  o.unset_env = {"KK_TEST_DROP"};
  o.env = {{"KK_TEST_KEEP", "override"}};
  auto r = base::run(o);
  REQUIRE(r);
  CHECK_FALSE(base::contains(r->output, "drop-me"));
  CHECK(base::contains(r->output, "KK_TEST_KEEP=override"));
  CHECK_FALSE(base::contains(r->output, "keep-me"));
  CHECK(base::contains(base::to_lower(r->output), "path="));
  base::unset_env("KK_TEST_DROP");
  base::unset_env("KK_TEST_KEEP");
}

TEST_CASE("runner: the output reaches on_output as it comes and is kept as well (ADR 0037)") {
  std::string streamed;
  int pieces = 0;
  base::RunOptions ro{base::shell_argv(kTwoPieces), {}, 10s};
  ro.on_output = [&](std::string_view s) {
    streamed += s;
    ++pieces;
  };
  auto r = base::run(ro);
  REQUIRE(r);
  CHECK(r->ok());
  CHECK(streamed == r->output);
  CHECK(base::contains(streamed, "one"));
  CHECK(base::contains(streamed, "two"));
  CHECK(pieces >= 2);  // "one" came before "two" was written
}
