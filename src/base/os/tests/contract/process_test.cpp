#include <doctest/doctest.h>
#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#ifdef __linux__
#include <sys/resource.h>
#endif
#ifndef _WIN32
#include <pthread.h>
#include <signal.h>

#include <csignal>
#endif

#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace std::chrono_literals;
#ifdef _WIN32
// The same commands for cmd.exe (docs/adr/0046).
const char* const kOutErr = "echo out& echo err 1>&2& exit 3";
const char* const kEnv = "set";
const char* const kSlow = "ping -n 30 127.0.0.1 >nul";
const char* const kTwoPieces = "echo one& ping -n 2 127.0.0.1 >nul& echo two 1>&2";
// A program that starts another one, which writes a line about once a second for half a minute.
const char* const kNested = "cmd /c \"for /l %i in (1,1,30) do @(echo beat>>beats.txt& ping -n 2 127.0.0.1 >nul)\"";
constexpr auto kBeat = 1500ms;
#else
const char* const kOutErr = "echo out; echo err 1>&2; exit 3";
const char* const kEnv = "env";
const char* const kSlow = "sleep 30";
const char* const kTwoPieces = "echo one; sleep 0.2; echo two 1>&2";
const char* const kNested = "(for i in $(seq 200); do echo beat >> beats.txt; sleep 0.1; done) & wait";
constexpr auto kBeat = 150ms;
#endif

TEST_CASE("runner: runs a process and captures merged output") {
  auto r = base::run({base::shell_argv(kOutErr), {}, 10s});
  REQUIRE(r);
  CHECK(r->exit_code == 3);
  CHECK_FALSE(r->timed_out);
  CHECK(base::contains(r->output, "out"));
  CHECK(base::contains(r->output, "err"));
}

#ifdef _WIN32
TEST_CASE("runner: the quotes of a command reach cmd.exe as they are written, those of an argument the program (T-0004)") {
  test::TempDir dir("two words");
  REQUIRE(base::write_file(dir / "say.cmd", "@echo said %1\r\n"));
  const auto say = (dir / "say.cmd").string();
  const auto said = [](const base::RunOptions& o) {
    const auto r = base::run(o);
    return r ? fmt::format("{} {}", r->exit_code, base::trim(r->output)) : r.error().message;
  };
  CHECK(said({base::shell_argv("\"" + say + "\" \"a b\""), {}, 10s}) == "0 said \"a b\"");
  CHECK(said({base::shell_argv("\"" + say + "\" one && \"" + say + "\" \"two & three\""), {}, 10s}) == "0 said one\r\nsaid \"two & three\"");
  CHECK(said({base::shell_argv("echo \"two words\""), {}, 10s}) == "0 \"two words\"");
  CHECK(said({{say, "a b"}, {}, 10s}) == "0 said \"a b\"");
  // What follows a quote inside an argument is no command.
  const auto sly = said({{say, "x\" & echo sly"}, {}, 10s});
  CHECK_MESSAGE(sly.find("\nsly") == std::string::npos, sly);
}
#endif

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

TEST_CASE("runner: what a process past its timeout started ends with it") {
  test::TempDir dir("runner");
  const auto t0 = std::chrono::steady_clock::now();
  const auto r = base::run({base::shell_argv(kNested), dir.path(), 4 * kBeat});
  REQUIRE(r);
  CHECK(r->timed_out);
  CHECK(std::chrono::steady_clock::now() - t0 < 4 * kBeat + 3s);  // not only when the last of them has ended
  const auto beats = std::filesystem::file_size(dir / "beats.txt");
  CHECK(beats > 0);
  std::this_thread::sleep_for(3 * kBeat);
  CHECK(std::filesystem::file_size(dir / "beats.txt") == beats);
}

TEST_CASE("runner: a program is asked to end when its caller stops, with all it started (ADR 0098)") {
  test::TempDir dir("runner");
#ifdef _WIN32
  const std::string beats = kNested;
#else
  // It puts its things in order and leaves what it started to itself.
  const std::string beats = "(for i in $(seq 200); do echo beat >> beats.txt; sleep 0.1; done) & trap 'echo tidy; exit 5' TERM; echo ready; while :; do sleep 0.05; done";
#endif
  base::RunOptions o{base::shell_argv(beats), dir.path(), 30s};
  int asked = 0;
  o.stop = [&] {
    ++asked;
    return std::filesystem::exists(dir / "beats.txt");
  };
  const auto t0 = std::chrono::steady_clock::now();
  const auto r = base::run(o);
  REQUIRE(r);
  CHECK(r->stopped);
  CHECK_FALSE(r->timed_out);
  CHECK_FALSE(r->ok());
  CHECK(asked > 0);
  CHECK(std::chrono::steady_clock::now() - t0 < 10s);
#ifndef _WIN32
  CHECK(r->exit_code == 5);
  CHECK_MESSAGE(base::contains(r->output, "tidy"), r->output);  // its last words are read as well
#endif
  const auto size = std::filesystem::file_size(dir / "beats.txt");
  std::this_thread::sleep_for(3 * kBeat);
  CHECK(std::filesystem::file_size(dir / "beats.txt") == size);
}

#ifndef _WIN32
TEST_CASE("runner: a program that does not end when it is asked to is ended after its time (ADR 0098)") {
  base::RunOptions o{base::shell_argv("trap '' TERM; echo ready; while :; do sleep 0.05; done"), {}, 30s};
  o.stop = [] { return true; };
  o.stop_time = 300ms;
  const auto t0 = std::chrono::steady_clock::now();
  const auto r = base::run(o);
  REQUIRE(r);
  CHECK(r->stopped);
  CHECK_FALSE(r->ok());
  CHECK(std::chrono::steady_clock::now() - t0 >= 300ms);
  CHECK(std::chrono::steady_clock::now() - t0 < 5s);
}
#endif

#ifndef _WIN32
TEST_CASE("runner: a signal to the caller does not end what it runs, its own answer does (ADR 0098)") {
  const auto before = std::signal(SIGUSR1, [](int) {});
  base::RunOptions o{base::shell_argv("sleep 0.8; echo done; exit 3"), {}, 10s};
  o.stop = [] { return false; };
  const std::jthread calls([caller = ::pthread_self()] {
    std::this_thread::sleep_for(200ms);
    ::pthread_kill(caller, SIGUSR1);
  });
  const auto r = base::run(o);
  std::signal(SIGUSR1, before);
  REQUIRE(r);
  CHECK(r->exit_code == 3);
  CHECK(base::contains(r->output, "done"));
}
#endif

TEST_CASE("runner: nobody stops it, so it ends by itself (ADR 0098)") {
  base::RunOptions o{base::shell_argv(kOutErr), {}, 10s};
  o.stop = [] { return false; };
  const auto r = base::run(o);
  REQUIRE(r);
  CHECK_FALSE(r->stopped);
  CHECK(r->exit_code == 3);
  CHECK(base::contains(r->output, "out"));
  CHECK(base::contains(r->output, "err"));
}

TEST_CASE("runner: what a process leaves behind when it ends by itself goes on") {
  test::TempDir dir("runner");
#ifdef _WIN32
  const char* const leaves = "start /b cmd /c \"ping -n 2 127.0.0.1 >nul& echo done>later.txt\" >nul 2>nul";
#else
  const char* const leaves = "(sleep 0.3; echo done > later.txt) > /dev/null 2>&1 &";
#endif
  const auto r = base::run({base::shell_argv(leaves), dir.path(), 10s});
  REQUIRE(r);
  CHECK(r->ok());
  for (int i = 0; i < 100 && !std::filesystem::exists(dir / "later.txt"); ++i) std::this_thread::sleep_for(50ms);
  CHECK(std::filesystem::exists(dir / "later.txt"));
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
#ifndef _WIN32
  // Without a shell between them: the program finds one value, the given one.
  const base::RunOptions plain{{"env"}, {}, 10s, {{"KK_TEST_KEEP", "override"}}, false};
  r = base::run(plain);
  REQUIRE(r);
  CHECK(base::contains(r->output, "KK_TEST_DROP=drop-me"));
  CHECK(base::contains(r->output, "KK_TEST_KEEP=override"));
  CHECK_FALSE(base::contains(r->output, "keep-me"));
#endif
  base::unset_env("KK_TEST_DROP");
  base::unset_env("KK_TEST_KEEP");
}

#ifdef __linux__
TEST_CASE("runner: a program that may well crash leaves no core, the next one has the limit it always had") {
  const auto limit = [](bool no_core) {
    base::RunOptions o;
    o.argv = base::shell_argv("awk '/^Max core/ {print $5}' /proc/self/limits");
    o.no_core = no_core;
    const auto r = base::run(o);
    return r ? std::string(base::trim(r->output)) : r.error().message;
  };
  rlimit own{};
  REQUIRE(::getrlimit(RLIMIT_CORE, &own) == 0);
  const auto usual = own.rlim_cur == RLIM_INFINITY ? std::string("unlimited") : std::to_string(own.rlim_cur);
  CHECK(limit(false) == usual);
  CHECK(limit(true) == "1");  // one byte: Linux does not call the program that would collect the core
  CHECK(limit(false) == usual);
  // With none that program is called all the same.
  auto none = own;
  none.rlim_cur = 0;
  REQUIRE(::setrlimit(RLIMIT_CORE, &none) == 0);
  const auto still = limit(true);
  const auto back = limit(false);
  REQUIRE(::setrlimit(RLIMIT_CORE, &own) == 0);
  CHECK(still == "1");
  CHECK(back == "0");
}

TEST_CASE("runner: a program starts at once also where very many files may be open, and may open as many (T-0010)") {
  rlimit own{};
  REQUIRE(::getrlimit(RLIMIT_NOFILE, &own) == 0);
  rlimit high = own;
  high.rlim_cur = std::min<rlim_t>(own.rlim_max, 500'000);
  REQUIRE(::setrlimit(RLIMIT_NOFILE, &high) == 0);
  auto quickest = 10'000ms;
  for (int i = 0; i < 5; ++i) {
    const auto r = base::run({base::shell_argv("exit 0"), {}, 10s});
    if (r) quickest = std::min(quickest, r->duration);
  }
  const auto asked = base::run({base::shell_argv("sleep 0.2; ulimit -Sn; ulimit -Hn"), {}, 10s});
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
