#include <doctest/doctest.h>
#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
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
// Longer than kPause in all, and never silent for so long.
const char* const kTalks = "for /l %i in (1,1,7) do @(echo step %i& ping -n 2 127.0.0.1 >nul)";
constexpr auto kPause = 5000ms;
const char* const kEndless = "for /l %i in (1,0,2) do @echo Enter a command:";
#else
const char* const kOutErr = "echo out; echo err 1>&2; exit 3";
const char* const kEnv = "env";
const char* const kSlow = "sleep 30";
const char* const kTwoPieces = "echo one; sleep 0.2; echo two 1>&2";
const char* const kNested = "(for i in $(seq 200); do echo beat >> beats.txt; sleep 0.1; done) & wait";
constexpr auto kBeat = 150ms;
const char* const kTalks = "for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do echo step $i; sleep 0.1; done";
constexpr auto kPause = 1000ms;
const char* const kEndless = "while :; do echo Enter a command:; done";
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

TEST_CASE("runner: a program that goes on writing runs to its end, however long it takes (ADR 0100)") {
  base::RunOptions o{base::shell_argv(kTalks), {}, 0ms};  // no limit in all
  o.silence = kPause;
  for (const bool asked : {false, true}) {
    CAPTURE(asked);
    if (asked) o.stop = [] { return false; };
    const auto r = base::run(o);
    REQUIRE(r);
    CHECK_MESSAGE(r->ok(), r->output);
    CHECK_FALSE(r->hung);
    CHECK(r->cut.empty());
    CHECK(r->duration > kPause);
    CHECK_FALSE(base::contains(r->output, "[karkas]"));
  }
}

TEST_CASE("runner: a program that writes nothing for the time it may be silent hangs and is ended with all it started (ADR 0100)") {
  for (const bool asked : {false, true}) {
    CAPTURE(asked);
    test::TempDir dir("runner");
#ifdef _WIN32
    const std::string command = std::string("echo begin& ") + kNested;
#else
    const std::string command = std::string("echo begin; ") + kNested;
#endif
    base::RunOptions o{base::shell_argv(command), dir.path(), 0ms};
    o.silence = 4 * kBeat;
    if (asked) o.stop = [] { return false; };
    const auto t0 = std::chrono::steady_clock::now();
    const auto r = base::run(o);
    REQUIRE(r);
    CHECK(r->hung);
    CHECK(r->timed_out);
    CHECK_FALSE(r->stopped);
    CHECK_FALSE(r->ok());
    CHECK(std::chrono::steady_clock::now() - t0 >= 4 * kBeat);
    CHECK(std::chrono::steady_clock::now() - t0 < 4 * kBeat + 5s);
    CHECK(base::contains(r->cut, "wrote nothing for"));
    CHECK(base::contains(r->output, "begin"));
    CHECK_MESSAGE(base::contains(r->output, r->cut), r->output);  // who reads only the output learns it too
    const auto beats = std::filesystem::file_size(dir / "beats.txt");
    CHECK(beats > 0);
    std::this_thread::sleep_for(3 * kBeat);
    CHECK(std::filesystem::file_size(dir / "beats.txt") == beats);
  }
}

TEST_CASE("runner: time in which nobody listened is no silence of the program (ADR 0100)") {
  // A laptop that sleeps or Ctrl+Z stops the caller too: here it is busy with something else for 2 of the 3 seconds.
#ifdef _WIN32
  const char* const late = "ping -n 4 127.0.0.1 >nul& echo done";
#else
  const char* const late = "sleep 3; echo done";
#endif
  base::RunOptions o{base::shell_argv(late), {}, 0ms};
  o.silence = 2s;
  bool busy = true;
  o.stop = [&] {
    if (std::exchange(busy, false)) std::this_thread::sleep_for(2s);
    return false;
  };
  const auto r = base::run(o);
  REQUIRE(r);
  CHECK_MESSAGE(r->ok(), r->cut);
  CHECK(base::contains(r->output, "done"));
}

TEST_CASE("runner: a program that writes without an end is ended once it has written more than it may (ADR 0100)") {
  base::RunOptions o{base::shell_argv(kEndless), {}, 60s};
  o.silence = 30s;
  o.flood = 20'000;
  o.max_output = 1000;
  const auto t0 = std::chrono::steady_clock::now();
  const auto r = base::run(o);
  REQUIRE(r);
  CHECK(r->hung);
  CHECK_FALSE(r->ok());
  CHECK(std::chrono::steady_clock::now() - t0 < 20s);
  CHECK_MESSAGE(base::contains(r->cut, "without an end"), r->cut);
  CHECK(base::contains(r->output, "Enter a command:"));
  CHECK(r->output.size() < 10'000);  // what is kept has its own limit
}

TEST_CASE("runner: why a program was ended before its end is said in words (ADR 0100)") {
  base::RunOptions o{base::shell_argv(kSlow), {}, 300ms};
  auto r = base::run(o);
  REQUIRE(r);
  CHECK(r->cut == "it took longer than 300 ms");
  CHECK_FALSE(r->hung);
  o.timeout = 30s;
  o.stop = [] { return true; };
  o.stop_time = 300ms;
  r = base::run(o);
  REQUIRE(r);
  CHECK(r->cut == "it was stopped");
  CHECK_FALSE(r->hung);
  r = base::run({base::shell_argv(kOutErr), {}, 10s});
  REQUIRE(r);
  CHECK(r->cut.empty());  // it ended by itself, badly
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

TEST_CASE("runner: what a program writes to its errors can be kept apart from its answer (T-0045)") {
  base::RunOptions ro{base::shell_argv(kOutErr), {}, 10s};
  ro.errors_apart = true;
  std::string streamed;
  ro.on_output = [&](std::string_view s) { streamed += s; };
  const auto r = base::run(ro);
  REQUIRE(r);
  CHECK(r->exit_code == 3);
  CHECK(base::trim(r->output) == "out");
  CHECK(base::trim(r->errors) == "err");
  CHECK(r->complaint() == r->errors);
  CHECK(streamed.size() == r->output.size() + r->errors.size());
  // Merged as ever where nobody asks for it; a program that complains in its answer alone has said so there.
  ro.errors_apart = false;
  const auto merged = base::run(ro);
  REQUIRE(merged);
  CHECK(merged->errors.empty());
  CHECK(base::contains(merged->output, "err"));
  CHECK(merged->complaint() == merged->output);
}

#ifndef _WIN32
TEST_CASE("runner: errors kept apart stop no program, whichever it writes to and whichever it closes first (T-0045)") {
  base::RunOptions ro{{"sh", "-c", "i=0; while [ $i -lt 20000 ]; do echo of the errors 1>&2; echo of the answer; i=$((i+1)); done"}, {}, 30s};
  ro.errors_apart = true;
  const auto r = base::run(ro);
  REQUIRE(r);
  CHECK(r->ok());
  CHECK(r->output.size() == 20000 * std::string_view("of the answer\n").size());
  CHECK(r->errors.size() == 20000 * std::string_view("of the errors\n").size());
  for (const char* command : {"exec 1>&-; sleep 0.1; echo late 1>&2", "echo late 1>&2; exec 2>&-; sleep 0.1; echo answer"}) {
    CAPTURE(command);
    ro.argv = {"sh", "-c", command};
    const auto late = base::run(ro);
    REQUIRE(late);
    CHECK(late->ok());
    CHECK(late->errors == "late\n");
  }
  ro.argv = {"sh", "-c", "echo of the errors 1>&2; sleep 30"};
  ro.timeout = 300ms;
  const auto slow = base::run(ro);
  REQUIRE(slow);
  CHECK(slow->timed_out);
  CHECK(slow->errors == "of the errors\n");
}
#endif
