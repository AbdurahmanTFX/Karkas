#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <string>
#include <thread>

#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/test/programs.hpp"
#include "kk/test/support.hpp"
#ifdef _WIN32
#include "kk/base/win_process.hpp"
#else
#include <sys/wait.h>
#include <cerrno>
#endif

using namespace kk;
using namespace kk::test;

TEST_CASE("platform: UTC time both ways, this process alive, a file made once, an exclusive lock") {
  std::time_t t = 1700000000;  // 2023-11-14 22:13:20 UTC
  auto tm = base::utc_tm(t);
  CHECK(tm.tm_year == 123);
  CHECK(tm.tm_mon == 10);
  CHECK(tm.tm_mday == 14);
  CHECK(tm.tm_hour == 22);
  CHECK(base::utc_time(tm) == t);
  CHECK(base::pid_alive(base::current_pid()));
  CHECK_FALSE(base::pid_alive(0));

  test::TempDir d{"platform"};
  auto f = d.path() / "once.lock";
  CHECK(base::create_exclusive(f, "1 me\n"));
  CHECK_FALSE(base::create_exclusive(f));
  CHECK(base::read_file(f).value_or("") == "1 me\n");
  {
    CHECK_FALSE(base::lock_held(d.path() / "build.lock"));  // there is no such file, and none is made
    CHECK_FALSE(std::filesystem::exists(d.path() / "build.lock"));
    base::FileLock lock(d.path() / "build.lock");
    CHECK(base::lock_held(d.path() / "build.lock"));
    CHECK(lock.locked());
  }
  CHECK_FALSE(base::lock_held(d.path() / "build.lock"));
  base::FileLock again(d.path() / "build.lock");
  CHECK(again.locked());
}

TEST_CASE("platform: the environment, a variable set and unset, a program found in PATH") {
  base::set_env("KK_PLATFORM_TEST", "yes");
  auto env = base::environment();
  CHECK(std::ranges::find(env, std::string("KK_PLATFORM_TEST=yes")) != env.end());
  base::unset_env("KK_PLATFORM_TEST");
  env = base::environment();
  CHECK(std::ranges::none_of(env, [](const std::string& e) { return e.starts_with("KK_PLATFORM_TEST=yes"); }));
#ifdef _WIN32
  auto cmd = base::find_in_path("cmd");
  CHECK(base::is_executable(cmd));
#else
  auto sh = base::find_in_path("sh");
  CHECK(sh.find('/') != std::string::npos);
  CHECK(base::is_executable(sh));
#endif
  CHECK(base::find_in_path("kk-no-such-program") == "kk-no-such-program");
  CHECK_FALSE(base::config_home().empty());
}

TEST_CASE("platform: expand_editor_argv preserves special characters without shell expansion and spawn_detached leaves no zombies") {
  auto v1 = base::expand_editor_argv("code -g {file}:{line}", "C:\\repo\\a\"&calc.cpp", 42);
  REQUIRE(v1.size() == 3);
  CHECK(v1[0] == "code");
  CHECK(v1[1] == "-g");
  CHECK(v1[2] == "C:\\repo\\a\"&calc.cpp:42");

  auto v2 = base::expand_editor_argv("\"C:\\Program Files\\VS Code\\Code.exe\" -g \"{file}:{line}\"", "C:\\dir with space\\f%PATH%.hpp", 0);
  REQUIRE(v2.size() == 3);
  CHECK(v2[0] == "C:\\Program Files\\VS Code\\Code.exe");
  CHECK(v2[1] == "-g");
  CHECK(v2[2] == "C:\\dir with space\\f%PATH%.hpp:1");

  CHECK_FALSE(base::spawn_detached({"kk-definitely-nonexistent-program-xyz"}));
#ifndef _WIN32
  CHECK(base::spawn_detached({"/bin/sh", "-c", "exit 0"}));
  std::this_thread::sleep_for(std::chrono::milliseconds(30));
  int st = 0;
  pid_t reaped = ::waitpid(-1, &st, WNOHANG);
  CHECK(reaped == -1);
  CHECK(errno == ECHILD);
#endif
}

#ifdef _WIN32
TEST_CASE("win process: arguments quoted as the runtime splits them again") {
  using base::win::quote_arg;
  CHECK(quote_arg(L"plain") == L"plain");
  CHECK(quote_arg(L"") == L"\"\"");
  CHECK(quote_arg(L"two words") == L"\"two words\"");
  CHECK(quote_arg(L"say \"hi\"") == L"\"say \\\"hi\\\"\"");
  CHECK(quote_arg(L"C:\\dir with space\\") == L"\"C:\\dir with space\\\\\"");
  CHECK(base::win::narrow(base::win::widen("Каркас")) == "Каркас");
}

TEST_CASE("win process: output and errors through pipes, the exit code, input, a tree ended") {
  auto collect = [](base::win::Child& c, bool err) {
    std::string out;
    char buf[256];
    for (int i = 0; i < 400; ++i) {
      long n = err ? c.read_err(buf, sizeof buf) : c.read_out(buf, sizeof buf);
      if (n < 0) break;
      if (n > 0) out.append(buf, static_cast<std::size_t>(n));
      else std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return out;
  };
  base::win::SpawnSpec sp;
  sp.argv = {"cmd.exe", "/d", "/s", "/c", "echo out-line& echo err-line 1>&2& exit 3"};
  auto c = base::win::Child::spawn(sp);
  REQUIRE(c);
  CHECK(collect(*c, false).find("out-line") != std::string::npos);
  CHECK(collect(*c, true).find("err-line") != std::string::npos);
  CHECK(c->wait(10000) == 3);

  base::win::SpawnSpec waits;
  waits.argv = {"cmd.exe", "/d", "/v:on", "/s", "/c", "set /p x= & echo got !x!"};
  waits.in = base::win::SpawnSpec::Io::Pipe;
  auto w = base::win::Child::spawn(waits);
  REQUIRE(w);
  CHECK_FALSE(w->try_wait());
  REQUIRE(w->write_in("hello\r\n"));
  w->close_in();
  CHECK(collect(*w, false).find("got hello") != std::string::npos);
  CHECK(w->wait(10000).has_value());

  base::win::SpawnSpec stuck = waits;
  auto s = base::win::Child::spawn(stuck);  // waits for input that never comes
  REQUIRE(s);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  CHECK_FALSE(s->try_wait());
  s->kill_tree(137);
  CHECK(s->wait(10000) == 137);
}
#endif

TEST_CASE("platform: a program installed by fnm or npm is found although PATH does not name its folder (ADR 0084)") {
  test::TempDir d{"installed"};
#ifdef _WIN32
  const auto where = d.path() / "fnm" / "aliases" / "default";
  const auto program = make_program(where / "kk-fake-client.cmd");  // npm writes a .cmd next to the shell script
  test::write(where / "kk-fake-client", "#!/bin/sh\n");
#else
  const auto where = d.path() / "fnm" / "aliases" / "default" / "bin";
  const auto program = make_program(where / "kk-fake-client");
#endif
  CHECK(std::filesystem::path(base::find_in_dirs({d.path() / "none", where}, "kk-fake-client")) == program);
  CHECK(base::find_in_dirs({where}, "kk-no-such-program").empty());
  CHECK(base::find_installed("kk-fake-client").empty());
  const char* fnm = std::getenv("FNM_DIR");
  const std::string was = fnm != nullptr ? fnm : "";
  base::set_env("FNM_DIR", (d.path() / "fnm").string());
  CHECK(std::filesystem::path(base::find_installed("kk-fake-client")) == program);
  CHECK(base::find_installed(program.string()) == program.string());  // a path is taken as it is
  CHECK(base::find_installed((d.path() / "gone" / "x.exe").string()).empty());
  if (was.empty()) {
    base::unset_env("FNM_DIR");
  } else {
    base::set_env("FNM_DIR", was);
  }
}
