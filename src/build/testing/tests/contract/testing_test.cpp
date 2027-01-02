#include <doctest/doctest.h>

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <thread>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/cancel.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"
#include "kk/build/run.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

// A project with its own CMakeLists.txt, like imported code (ADR 0016).
void own_project(const test::TempDir& d) {
  test::write(d / "project.ksl", "@project own\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose runs\nkind entry\nthread main\nfiles src/main.cpp\n");
  test::write(d / "src/main.cpp", "int main() { return 0; }\n");
  test::write(d / "src/pass.cpp", "#include <cstdio>\nint main() { std::puts(\"\\x1b[1;32m*** No errors detected\\x1b[0m\"); }\n");
  test::write(d / "src/fail.cpp",
              "#include <cstdio>\nint main() { std::puts(\"noise\"); std::puts(\"check x == 2 has failed [1 != 2]\"); return 201; }\n");
  test::write(d / "CMakeLists.txt",
              "cmake_minimum_required(VERSION 3.20)\nproject(own CXX)\nadd_executable(app src/main.cpp)\n"
              "if(WITH_TESTS)\n  add_executable(pass src/pass.cpp)\n  add_executable(fail src/fail.cpp)\nendif()\n");
}

// The same command in the words of the system's shell (cmd.exe keeps the quotes of echo, has no true and no touch).
std::string shell(const char* unix_words, const char* windows_words) {
#ifdef _WIN32
  (void)unix_words;
  return windows_words;
#else
  (void)windows_words;
  return unix_words;
#endif
}

}  // namespace

TEST_CASE("testing: a project with its own CMakeLists.txt is built as it is and runs its own tests") {
  test::TempDir d{"own"};
  own_project(d);
  const auto cmake = test::read(d / "CMakeLists.txt");
  project::Config cfg;
  cfg.cmake_args = "-DWITH_TESTS=ON";
  // No [test] command and nothing registered with ctest: say how to configure it.
  {
    build::TestService svc(d.path(), cfg);
    auto r = svc.build_and_test({});
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    CHECK(r->build_ok);
    CHECK(base::contains(r->text, "set [test] command"));
  }
  CHECK(test::read(d / "CMakeLists.txt") == cmake);  // never written
  cfg.test_command = "build/pass";
  {
    build::TestService svc(d.path(), cfg);
    auto r = svc.build_and_test({"app"});
    REQUIRE(r);
    CHECK(r->ok);
    CHECK(base::contains(r->text, "tests (build/pass): ok"));
    CHECK(base::contains(r->text, "*** No errors detected"));
    CHECK_FALSE(base::contains(r->text, "\x1b["));  // colours removed
    CHECK(base::contains(r->text, "run as a whole"));
  }
  cfg.test_command = "build/fail";
  {
    build::TestService svc(d.path(), cfg);
    auto r = svc.build_and_test({});
    REQUIRE(r);
    CHECK_FALSE(r->ok);
    CHECK(base::contains(r->text, "FAILED (exit 201)"));
    CHECK(base::contains(r->text, "has failed [1 != 2]"));
  }
}

TEST_CASE("testing: a project's own build command builds it, Karkas configures nothing and collects warnings (ADR 0027)") {
  test::TempDir d{"owncmd"};
  own_project(d);
  project::Config cfg;
  cfg.build_command = shell("echo 'src/main.cpp:1:5: warning: unused variable [-Wunused-variable]' && echo '[1/1] Linking app'",
                            "echo src/main.cpp:1:5: warning: unused variable [-Wunused-variable]&& echo [1/1] Linking app");
  cfg.test_command = shell("true", "exit 0");
  {
    build::TestService svc(d.path(), cfg);
    auto r = svc.build_and_test({"app"});
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    CHECK(r->build_ok);
    CHECK(r->ok);
    CHECK(r->build_warnings == "src/main.cpp:1:5: warning: unused variable [-Wunused-variable]");
  }
  CHECK_FALSE(std::filesystem::exists(d / "build/CMakeCache.txt"));  // no configure by Karkas
  cfg.build_command = shell("echo 'src/main.cpp:2:1: error: expected ;' && exit 1", "echo src/main.cpp:2:1: error: expected ;&& exit 1");
  {
    build::TestService svc(d.path(), cfg);
    auto r = svc.build_and_test({});
    REQUIRE(r);
    CHECK_FALSE(r->build_ok);
    CHECK(base::contains(r->text, "src/main.cpp:2:1: error: expected ;"));
  }
  cfg.build_command = "exit 3";
  {
    build::TestService svc(d.path(), cfg);
    auto r = svc.build_and_test({});
    REQUIRE(r);
    CHECK_FALSE(r->build_ok);
    CHECK(base::contains(r->text, "build command failed (exit 3): exit 3"));
  }
}

TEST_CASE("testing: imported code without CMake is built and tested by its own commands, nothing is written beside it (ADR 0095)") {
  test::TempDir d{"makefile"};
  test::write(d / "project.ksl", "@project own\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose runs\nkind entry\nthread main\nfiles src/main.c\n");
  test::write(d / "src/main.c", "int main(void) { return 0; }\n");
  project::Config cfg;
  {
    build::TestService svc(d.path(), cfg);
    const auto r = svc.build_and_test({"app"});
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    CHECK_FALSE(r->build_ok);  // nothing compiled it, so nobody may believe that it compiles
    CHECK(base::contains(r->text, "[project] build_command"));
    const auto program = svc.build_program({}, {});
    REQUIRE_FALSE(program);
    CHECK(base::contains(program.error().message, "[project] build_command"));
  }
  cfg.build_command = shell("echo built by make", "echo built by make");
  {
    build::TestService svc(d.path(), cfg);
    const auto r = svc.build_and_test({"app"});
    REQUIRE(r);
    CHECK(r->ok);
    CHECK(base::contains(r->text, "no tests"));
    CHECK(base::contains(r->text, "[test] command"));  // and not what a build that Karkas made up has none of
  }
  cfg.test_command = shell("echo 3 of 3 pass", "echo 3 of 3 pass");
  {
    build::TestService svc(d.path(), cfg);
    const auto r = svc.build_and_test({"app"});
    REQUIRE(r);
    CHECK(r->ok);
    CHECK(base::contains(r->text, "tests (" + cfg.test_command + "): ok"));
  }
  cfg.test_command = "exit 4";
  {
    build::TestService svc(d.path(), cfg);
    const auto r = svc.build_and_test({});
    REQUIRE(r);
    CHECK_FALSE(r->ok);
    CHECK(base::contains(r->text, "FAILED (exit 4)"));
  }
  CHECK_FALSE(std::filesystem::exists(d / "CMakeLists.txt"));
  CHECK_FALSE(std::filesystem::exists(d / "cmake"));
  CHECK_FALSE(std::filesystem::exists(d / "build"));
}

TEST_CASE("testing: the counts of node --test are kept, its passed tests are not listed (ADR 0090)") {
  const std::string out =
      "\u2714 is_muted always reflects the latest boolean passed to set_muted (1.08ms)\n\u2714 unlock swallows constructor errors (11.8ms)\n"
      "\u2716 hose reduces foam (0.5ms)\n  AssertionError [ERR_ASSERTION]: 3 !== 2\n"
      "\u2139 tests 49\n\u2139 suites 0\n\u2139 pass 48\n\u2139 fail 1\n\u2139 cancelled 0\n\u2139 skipped 0\n\u2139 todo 0\n\u2139 duration_ms 377.1\n";
  const auto text = build::compress_test_output(out);
  CHECK(base::contains(text, "tests 49"));
  CHECK(base::contains(text, "pass 48"));
  CHECK(base::contains(text, "fail 1"));
  CHECK(base::contains(text, "hose reduces foam"));
  CHECK(base::contains(text, "AssertionError"));
  CHECK_FALSE(base::contains(text, "is_muted"));  // "passed" in the name of a test that passed
  CHECK_FALSE(base::contains(text, "unlock"));
}

TEST_CASE("testing: the compile check compiles the given files by compile_commands.json, writing nothing (ADR 0028)") {
  test::TempDir d{"owncc"};
  own_project(d);
  test::write(d / "src/ok.cpp", "int twice(int x) { return 2 * x; }\n");
  test::write(d / "src/warn.cpp", "int f() { int unused = 1; return 0; }\n");
  test::write(d / "src/bad.cpp", "int g() { return missing_name; }\n");
  // A multi-config build lists a file once per configuration; the release entry is the one compiled.
  std::string cc = "[\n";
  for (const char* f : {"ok", "warn", "bad"}) {
    for (const char* cfg : {"Debug", "Release"}) {
      cc += fmt::format(R"(  {{"directory": "{0}", "command": "c++ -Wall -DCFG_{2} -o obj/{2}/{1}.o -c {0}/src/{1}.cpp", "file": "{0}/src/{1}.cpp", "output": "obj/{2}/{1}.o"}},)",
                        base::replace_all(d.path().string(), "\\", "\\\\"), f, cfg) + "\n";
    }
  }
  cc.pop_back();
  cc.pop_back();
  cc += "\n]\n";
  test::write(d / "build/compile_commands.json", cc);
  project::Config cfg;
  build::TestService svc(d.path(), cfg);
  auto ok = svc.compile_check({"src/ok.cpp", "src/warn.cpp"});
  REQUIRE_MESSAGE(ok, (ok ? "" : ok.error().message));
  CHECK(ok->build_ok);
  CHECK(base::contains(ok->text, "compile check ok: src/ok.cpp src/warn.cpp"));
  CHECK(base::contains(ok->build_warnings, "src/warn.cpp:1:15: warning: unused variable"));
  CHECK_FALSE(std::filesystem::exists(d / "obj"));  // -fsyntax-only: no object written
  auto bad = svc.compile_check({"src/bad.cpp", "src/not_in_build.cpp"});
  REQUIRE(bad);
  CHECK_FALSE(bad->build_ok);
  CHECK(base::contains(bad->build_summary, "src/bad.cpp:1:18: error:"));  // GCC may quote with ‘ ’
  CHECK(base::contains(bad->build_summary, "missing_name"));
  CHECK(base::contains(bad->text, "not checked: src/not_in_build.cpp"));
}

TEST_CASE("testing: a verify_command checks the agents' work instead of the release build_command (ADR 0029)") {
  test::TempDir d{"verifycmd"};
  own_project(d);
  project::Config cfg;
  cfg.build_command = shell("touch release-was-built && echo '[1/1] Linking app (release, LTO)'",
                            "type nul > release-was-built && echo [1/1] Linking app");
  cfg.verify_command = shell("touch debug-was-built && echo '[1/1] Linking app (debug)'",
                             "type nul > debug-was-built && echo [1/1] Linking app");
  cfg.test_command = shell("true", "exit 0");
  build::TestService svc(d.path(), cfg);
  auto r = svc.build_and_test({"app"});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK(r->build_ok);
  CHECK(std::filesystem::exists(d / "debug-was-built"));
  CHECK_FALSE(std::filesystem::exists(d / "release-was-built"));
  // Without it the release build is the check, as before.
  cfg.verify_command.clear();
  build::TestService svc2(d.path(), cfg);
  REQUIRE(svc2.build_and_test({"app"}));
  CHECK(std::filesystem::exists(d / "release-was-built"));
}

TEST_CASE("testing: the test command gets the ticket's behaviour test files, and files of the test folder since its start (ADR 0029)") {
  test::TempDir d{"tickettests"};
  own_project(d);
  test::write(d / "tests/behaviour/old_test.txt", "old\n");
  project::Config cfg;
  cfg.build_command = shell("true", "exit 0");
  cfg.test_command = shell("printf '%s' \"$KK_TEST_FILES\" > seen.txt", "echo %KK_TEST_FILES%> seen.txt");
  cfg.test_dir = "tests/behaviour";
  auto since = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count() + 1;
  test::write(d / ".karkas/cache/ticket_tests.txt", fmt::format("# T-0001 since={}\ntests/behaviour/listed.txt\n", since));
  test::write(d / "tests/behaviour/listed.txt", "listed\n");
  test::write(d / "tests/behaviour/new_test.txt", "new\n");
  // new_test.txt counts as written after `since`: its time is set past it; old_test.txt stays before.
  std::filesystem::last_write_time(d / "tests/behaviour/new_test.txt",
                                   std::filesystem::file_time_type::clock::now() + std::chrono::seconds(5));
  std::filesystem::last_write_time(d / "tests/behaviour/old_test.txt",
                                   std::filesystem::file_time_type::clock::now() - std::chrono::seconds(60));
  build::TestService svc(d.path(), cfg);
  REQUIRE(svc.build_and_test({"app"}));
  auto seen = test::read(d / "seen.txt");
  CHECK(base::contains(seen, "tests/behaviour/listed.txt"));
  CHECK(base::contains(seen, "tests/behaviour/new_test.txt"));
  CHECK_FALSE(base::contains(seen, "old_test.txt"));
}

TEST_CASE("testing: doctest for target builds is the build tree's when it is there, else the copy carried by Karkas (ADR 0047)") {
  test::TempDir d{"doctest"};
  const auto embedded = base::templates::get("vendor/doctest/doctest.h");
  REQUIRE(embedded);
  CHECK(base::contains(*embedded, "DOCTEST_VERSION_MAJOR"));
  // A developer build: its build tree still has doctest.
  test::write(d / "tree/doctest/doctest.h", "// doctest\n");
  CHECK(build::TestService::doctest_include((d / "tree").string(), d / "data") == (d / "tree").string());
  CHECK_FALSE(std::filesystem::exists(d / "data"));
  // A package on another machine: the folder it was built in is not there (v0.1.0 passed it anyway).
  auto dir = build::TestService::doctest_include("/nonexistent/build/_deps/doctest-src", d / "data");
  REQUIRE_FALSE(dir.empty());
  CHECK(std::filesystem::path(dir).parent_path() == d / "data");
  CHECK(std::filesystem::path(dir).filename().string().starts_with("doctest-2."));
  CHECK(test::read(std::filesystem::path(dir) / "doctest/doctest.h") == *embedded);
  // Kept as it is; a damaged copy is written again.
  CHECK(build::TestService::doctest_include("", d / "data") == dir);
  test::write(std::filesystem::path(dir) / "doctest/doctest.h", "broken");
  CHECK(build::TestService::doctest_include("", d / "data") == dir);
  CHECK(test::read(std::filesystem::path(dir) / "doctest/doctest.h") == *embedded);
  // Fallback to project-local .karkas/cache when data_dir is unavailable (BUG-02).
  auto fb = build::TestService::doctest_include("", {}, d / ".karkas/cache");
  REQUIRE_FALSE(fb.empty());
  CHECK(fb == (d / ".karkas/cache").generic_string());
  CHECK(test::read(d / ".karkas/cache/doctest/doctest.h") == *embedded);
  // Nowhere to write it: nothing is passed, the generated CMake looks for doctest itself.
  CHECK(build::TestService::doctest_include("", {}).empty());
}

TEST_CASE("testing: a project in lang auto with C++ code is built for real and its program runs (ADR 0079)") {
  test::TempDir d{"auto_cpp"};
  test::write(d / "project.ksl", "@project game\nidea a small game\nlang    auto\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose runs the game\nkind entry\nthread main\n");
  test::write(d / "blocks/app/impl/main.cpp", "int main() { return missing_function(); }\n");
  project::Config cfg;
  {
    // Before ADR 0079 this was "build ok" with nothing compiled.
    build::TestService svc(d.path(), cfg);
    auto r = svc.build_and_test({"app"});
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    CHECK_FALSE(r->build_ok);
    CHECK_MESSAGE(base::contains(r->text, "missing_function"), r->text);
  }
  CHECK(base::contains(test::read(d / "project.ksl"), "lang    cpp\n"));

  test::write(d / "blocks/app/impl/main.cpp", "int main() { return 0; }\n");
  build::TestService svc(d.path(), cfg);
  auto b = svc.build_program([](std::string_view) {});
  REQUIRE_MESSAGE(b, (b ? "" : b.error().message));
  CHECK_MESSAGE(b->ok, b->log);
  auto schema = project::load_schema(d.path());
  REQUIRE(schema);
  auto t = build::run_target(*schema, cfg);
  CHECK_MESSAGE(t.ok(), t.error);
  CHECK(base::is_executable(d.path() / t.generated));
}

TEST_CASE("testing: build and run of a project without C++ and without a build command builds nothing (ADR 0079)") {
  test::TempDir d{"no_build"};
  test::write(d / "project.ksl", "@project tool\nlang    python\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose runs the tool\nkind entry\nthread main\n");
  test::write(d / "blocks/app/impl/main.py", "print('hi')\n");
  project::Config cfg;
  build::TestService svc(d.path(), cfg);
  auto b = svc.build_program([](std::string_view) {});
  REQUIRE_MESSAGE(b, (b ? "" : b.error().message));
  CHECK_MESSAGE(b->ok, b->summary);
  CHECK_FALSE(std::filesystem::exists(d / "CMakeLists.txt"));
}

TEST_CASE("testing: tests that go on writing run to their end, however long they take (ADR 0100)") {
  test::TempDir d{"long"};
  test::write(d / "project.ksl", "@project tool\nlang    python\n");
  project::Config cfg;
  cfg.silence_s = 2;
  cfg.build_command = shell("for i in 1 2 3 4 5 6 7 8; do echo step $i; sleep 0.3; done", "for /l %i in (1,1,4) do @(echo step %i& ping -n 2 127.0.0.1 >nul)");
  cfg.test_command = cfg.build_command;
  build::TestService svc(d.path(), cfg);
  const auto t0 = std::chrono::steady_clock::now();
  const auto r = svc.build_and_test({});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK_MESSAGE(r->ok, r->text);
  CHECK(r->cut.empty());
  CHECK(std::chrono::steady_clock::now() - t0 > std::chrono::seconds(4));
}

TEST_CASE("testing: tests that were ended before their end are neither passed nor failed (ADR 0100)") {
  test::TempDir d{"cut"};
  test::write(d / "project.ksl", "@project tool\nlang    python\n");
  const std::string hangs = shell("echo at test_seven > begun; echo at test_seven; sleep 12", "echo at test_seven> begun& echo at test_seven& ping -n 13 127.0.0.1 >nul");
  project::Config cfg;
  cfg.silence_s = 1;
  cfg.test_command = hangs;
  {  // they hang
    build::TestService svc(d.path(), cfg);
    const auto r = svc.build_and_test({});
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    CHECK(r->build_ok);
    CHECK_FALSE(r->ok);
    CHECK(r->cut == "it wrote nothing for 1 s");
    CHECK(r->blocks.empty());
    CHECK_MESSAGE(base::contains(r->text, "NOT FINISHED: it wrote nothing for 1 s"), r->text);
    CHECK_MESSAGE(base::contains(r->text, "at test_seven"), r->text);  // where they were
    CHECK_MESSAGE(base::contains(r->text, "silence_s"), r->text);      // what to do when they only think for so long
    CHECK_FALSE(base::contains(r->text, "FAILED"));
  }
  cfg.silence_s = 30;
  {  // the user stops them
    std::filesystem::remove(d / "begun");
    const base::CancelScope stops([&] { return std::filesystem::exists(d / "begun"); });
    build::TestService svc(d.path(), cfg);
    const auto t0 = std::chrono::steady_clock::now();
    const auto r = svc.build_and_test({});
    REQUIRE(r);
    CHECK_FALSE(r->ok);
    CHECK(r->cut == "it was stopped");
    CHECK_MESSAGE(base::contains(r->text, "NOT FINISHED: it was stopped"), r->text);
    CHECK_FALSE(base::contains(r->text, "silence_s"));
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(10));
  }
  cfg.silence_s = 1;
  cfg.build_command = hangs;
  {  // a build that hangs is no broken one
    build::TestService svc(d.path(), cfg);
    const auto r = svc.build_and_test({});
    REQUIRE(r);
    CHECK_FALSE(r->build_ok);
    CHECK(r->cut == "it wrote nothing for 1 s");
    CHECK_MESSAGE(base::contains(r->text, "the build is not finished: it wrote nothing for 1 s"), r->text);
    CHECK_FALSE(base::contains(r->text, "build failed"));
  }
}

#ifndef _WIN32  // the Python of a project is a link here
TEST_CASE("testing: the plain tests of Python run where pytest is not installed (ADR 0099)") {
  const auto python = base::find_in_path("python3");
  if (python == "python3") return;  // none here
  test::TempDir d{"no_pytest"};
  test::write(d / "project.ksl", "@project tool\nlang    python\n");
  test::write(d / "blocks/calc/block.ksl", "@block calc\npurpose counts\nkind leaf\nthread any\n");
  test::write(d / "blocks/calc/calc.py", "def add(a, b):\n    return a - b\n");
  test::write(d / "blocks/calc/tests/test_calc.py",
              "import unittest\nfrom blocks.calc.calc import add\n\ndef test_add():\n    print('noise')\n    assert add(2, 3) == 5, 'the sum'\n\n"
              "def test_none():\n    assert add(0, 0) == 0\n\nclass TestAll:\n    def setup_method(self):\n        self.one = 1\n\n    def test_one(self):\n        assert self.one == 1\n\n"
              "class Old(unittest.TestCase):\n    def test_old(self):\n        self.assertEqual(add(0, 0), 0)\n");
  test::write(d / "blocks/other/block.ksl", "@block other\npurpose reads\nkind leaf\nthread any\n");
  test::write(d / "blocks/other/other.py", "x = 1\n");
  test::write(d / "blocks/other/tests/test_other.py", "def test_file(tmp_path):\n    assert tmp_path\n");
  std::filesystem::create_directories(d / ".venv/bin");
  std::filesystem::create_symlink(python, d / ".venv/bin/python");
  project::Config cfg;
  cfg.test_command = ".venv/bin/pytest -q";
  build::TestService svc(d.path(), cfg);
  auto r = svc.build_and_test({});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CAPTURE(r->text);
  CHECK_FALSE(r->ok);
  CHECK(base::contains(r->text, "pytest is not installed"));
  CHECK(base::contains(r->text, "the sum"));
  CHECK(base::contains(r->text, "3 passed, 1 failed, 1 not run"));
  REQUIRE(r->blocks.size() == 2);
  CHECK(r->blocks[0].block == "calc");
  CHECK(r->blocks[0].failures == std::vector<std::string>{"unit: test_calc.py: test_add"});
  CHECK(r->blocks[1].block == "other");
  CHECK(base::contains(r->text, "test_other.py::test_file - needs pytest (tmp_path)"));

  // A test that ends the program has not passed, and neither have those behind it.
  {
    test::TempDir e{"ends"};
    test::write(e / "project.ksl", "@project tool\nlang    python\n");
    test::write(e / "blocks/calc/block.ksl", "@block calc\npurpose counts\nkind leaf\nthread any\n");
    test::write(e / "blocks/calc/calc.py", "x = 1\n");
    test::write(e / "blocks/calc/tests/test_calc.py", "import os\n\ndef test_a():\n    os._exit(0)\n\ndef test_b():\n    assert 1 == 2\n");
    auto q = build::TestService(e.path(), {}).build_and_test({});
    REQUIRE(q);
    if (base::contains(q->text, "pytest is not installed")) {
      CHECK_MESSAGE(!q->ok, q->text);
      CHECK_MESSAGE(base::contains(q->text, "ended before its tests were done"), q->text);
    }
  }

  // All of them left out: nothing was tested, of one block as of the whole project.
  {
    test::TempDir e{"all_skipped"};
    test::write(e / "project.ksl", "@project tool\nlang    python\n");
    test::write(e / "blocks/empty/block.ksl", "@block empty\npurpose has no test\nkind leaf\nthread any\n");
    test::write(e / "blocks/empty/empty.py", "x = 1\n");
    for (const std::string id : {"calc", "text"}) {
      test::write(e / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose counts\nkind leaf\nthread any\n");
      test::write(e / ("blocks/" + id + "/" + id + ".py"), "x = 1\n");
      test::write(e / ("blocks/" + id + "/tests/test_" + id + ".py"), "import unittest\n\n@unittest.skip('later')\nclass A(unittest.TestCase):\n    def test_a(self):\n        self.assertEqual(1, 2)\n");
    }
    project::Config own;
    own.test_command = "python3 -m pytest -q";
    build::TestService s(e.path(), own);
    for (const auto& asked : {std::vector<std::string>{}, std::vector<std::string>{"text"}}) {
      auto q = s.build_and_test(asked);
      REQUIRE(q);
      CAPTURE(q->text);
      CHECK(q->ok);
      CHECK(q->untested);
      CHECK(base::contains(q->text, "NOTHING WAS TESTED"));
      CHECK(q->not_tested.size() == (asked.empty() ? 2 : 1));
      CHECK(q->not_tested.contains("text"));
    }
    test::write(e / "blocks/text/tests/test_text.py", "def test_a():\n    pass\n");
    auto q = s.build_and_test({});
    REQUIRE(q);
    CHECK_MESSAGE(!q->untested, q->text);
    CHECK(q->not_tested.empty());
  }

  // One block alone, although pytest is missing (ADR 0100).
  r = svc.build_and_test({"other"});
  REQUIRE(r);
  CHECK(r->alone);
  CHECK_MESSAGE(base::contains(r->text, "test_other.py::test_file - needs pytest (tmp_path)"), r->text);
  CHECK_FALSE(base::contains(r->text, "the sum"));

  // Only what is asked for, and it passes.
  test::write(d / "blocks/calc/calc.py", "def add(a, b):\n    return a + b\n");
  cfg.test_command = ".venv/bin/python -m pytest -q blocks/calc";
  std::filesystem::remove(d / ".venv/bin/python");  // the link: written through it the file of the system would be changed
  REQUIRE_FALSE(std::filesystem::exists(d / ".venv/bin/python"));
  test::write(d / ".venv/bin/python", "#!/bin/sh\nif [ \"$1 $2\" = \"-m pytest\" ]; then echo \"$0: No module named pytest\"; exit 1; fi\nexec '" + python + "' \"$@\"\n");
  std::filesystem::permissions(d / ".venv/bin/python", std::filesystem::perms::owner_all);
  r = svc.build_and_test({});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK_MESSAGE(r->ok, r->text);
  CHECK(base::contains(r->text, "4 passed"));
}

TEST_CASE("testing: pytest and unittest are asked for the test files of one block (ADR 0100)") {
  const auto python = base::find_in_path("python3");
  if (python == "python3") return;  // none here
  test::TempDir d{"python_alone"};
  test::write(d / "project.ksl", "@project tool\nlang    python\n");
  test::write(d / "blocks/calc/block.ksl", "@block calc\npurpose counts\nkind leaf\nthread any\n");
  test::write(d / "blocks/calc/calc.py", "x = 1\n");
  test::write(d / "blocks/calc/tests/test_calc.py", "import unittest\n\nclass Calc(unittest.TestCase):\n    def test_one(self):\n        self.assertEqual(1, 1)\n");
  test::write(d / "blocks/calc/tests/conftest.py", "\n");
  test::write(d / "blocks/other/block.ksl", "@block other\npurpose reads\nkind leaf\nthread any\n");
  test::write(d / "blocks/other/other.py", "x = 1\n");
  test::write(d / "blocks/other/tests/other_test.py", "import unittest\n\nclass Other(unittest.TestCase):\n    def test_two(self):\n        self.fail('not yet')\n");
  // pytest, or what is called so: it says its words.
  test::write(d / "tools/pytest", "#!/bin/sh\nfor w in \"$@\"; do echo \"passed <$w>\"; done\n");
  std::filesystem::permissions(d / "tools/pytest", std::filesystem::perms::owner_all);
  project::Config cfg;
  auto words = [&](const std::string& command, const std::vector<std::string>& blocks) {
    cfg.test_command = command;
    build::TestService svc(d.path(), cfg);
    const auto r = svc.build_and_test(blocks);
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    CHECK(r->ok);
    std::string out;
    for (const auto& l : base::split(r->text, '\n')) {
      if (l.starts_with("passed <")) out += l.substr(7);
    }
    return out;
  };
  CHECK(words("tools/pytest -q", {"calc"}) == "<-q><blocks/calc/tests/test_calc.py>");
  CHECK(words("tools/pytest -q", {"calc", "other"}) == "<-q><blocks/calc/tests/test_calc.py><blocks/other/tests/other_test.py>");
  // The files and folders it names go, its options stay with their values.
  CHECK(words("tools/pytest blocks -k 'not slow' -c tools/pytest blocks/other/tests/other_test.py::Other 'blocks/*/tests' -x", {"calc"}) ==
        "<-k><not slow><-c><tools/pytest><-x><blocks/calc/tests/test_calc.py>");
  CHECK(words("tools/pytest blocks", {}) == "<blocks>");
  // unittest finds its tests by folder: the script of Karkas takes the files.
  cfg.test_command = "python3 -m unittest discover -s blocks -p '*test*.py'";
  build::TestService svc(d.path(), cfg);
  auto r = svc.build_and_test({"calc"});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK_MESSAGE(r->ok, r->text);
  CHECK(r->alone);
  CHECK_MESSAGE(base::contains(r->text, "1 passed"), r->text);
  r = svc.build_and_test({"other"});
  REQUIRE(r);
  CHECK_FALSE(r->ok);
  CHECK_MESSAGE(base::contains(r->text, "not yet"), r->text);
}

TEST_CASE("testing: go is asked for the folders with the tests of one block (ADR 0100)") {
  test::TempDir d{"go_alone"};
  test::write(d / "project.ksl", "@project tool\nlang    go\n");
  for (const std::string b : {"ring", "other", "bare"}) {
    test::write(d / ("blocks/" + b + "/block.ksl"), "@block " + b + "\npurpose works\nkind leaf\nthread any\n");
    test::write(d / ("blocks/" + b + "/" + b + ".go"), "package " + b + "\n");
  }
  test::write(d / "blocks/ring/ring_test.go", "package ring\n");  // beside the code, as Go has it
  test::write(d / "blocks/ring/tests/unit/turns_test.go", "package unit\n");
  test::write(d / "blocks/ring/tests/unit/ends_test.go", "package unit\n");
  test::write(d / "blocks/other/other_test.go", "package other\n");
  test::write(d / "tools/go", "#!/bin/sh\nfor w in \"$@\"; do echo \"passed <$w>\"; done\n");
  std::filesystem::permissions(d / "tools/go", std::filesystem::perms::owner_all);
  project::Config cfg;
  cfg.test_command = "tools/go test -count 1 -v ./...";
  build::TestService svc(d.path(), cfg);
  auto words = [&](const std::string& block) {
    const auto r = svc.build_and_test({block});
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    CHECK(r->ok);
    CHECK(r->alone);
    std::string out;
    for (const auto& l : base::split(r->text, '\n')) {
      if (l.starts_with("passed <")) out += l.substr(7);
    }
    return out;
  };
  CHECK(words("ring") == "<test><-count><1><-v><./blocks/ring><./blocks/ring/tests/unit>");
  CHECK(words("other") == "<test><-count><1><-v><./blocks/other>");
  CHECK(words("bare").empty());
}
#endif

TEST_CASE("testing: the tests of one block run alone where ctest knows whose they are (ADR 0100)") {
  test::TempDir d{"labels"};
  test::write(d / "project.ksl", "@project own\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  for (const std::string b : {"ring", "ring.fast", "player", "bare"}) {
    test::write(d / ("blocks/" + base::replace_all(b, ".", "/") + "/block.ksl"), "@block " + b + "\npurpose works\nkind " + (b == "ring" ? "group" : "leaf\nthread any") + "\n");
  }
  test::write(d / "CMakeLists.txt",
              "cmake_minimum_required(VERSION 3.20)\nproject(own NONE)\nenable_testing()\n"
              "add_test(NAME \"ring.fast/ring: turns (round)\" COMMAND ${CMAKE_COMMAND} -E echo ring turns)\n"
              "add_test(NAME \"player/player: plays\" COMMAND ${CMAKE_COMMAND} -E false)\n"
              "add_test(NAME \"player/player: stops\" COMMAND ${CMAKE_COMMAND} -E false)\n"
              "add_test(NAME smoke COMMAND ${CMAKE_COMMAND} -E false)\n"
              "set_tests_properties(\"ring.fast/ring: turns (round)\" PROPERTIES LABELS \"ring.fast;slow\")\n"
              "set_tests_properties(\"player/player: plays\" \"player/player: stops\" PROPERTIES LABELS player)\n");
  project::Config cfg;
  for (const std::string command : {"", "ctest --test-dir build --output-on-failure -j2"}) {
    CAPTURE(command);
    cfg.test_command = command;
    build::TestService svc(d.path(), cfg);
    auto r = svc.build_and_test({"ring.fast", "ring"});
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    CHECK_MESSAGE(r->ok, r->text);  // the others fail and did not run
    CHECK(r->alone);
    CHECK_FALSE(base::contains(r->text, "run as a whole"));
    r = svc.build_and_test({"player"});
    REQUIRE(r);
    CHECK_FALSE(r->ok);
    CHECK(r->alone);
    REQUIRE_MESSAGE(r->blocks.size() == 1, r->text);
    CHECK(r->blocks[0].block == "player");
    CHECK(r->blocks[0].failures == std::vector<std::string>{"unit: player: plays", "unit: player: stops"});
    // A block without a test: nothing runs instead, and the answer says so.
    r = svc.build_and_test({"bare"});
    REQUIRE(r);
    CHECK(r->ok);
    CHECK(r->alone);
    CHECK_MESSAGE(r->text.starts_with("tests none found of bare"), r->text);
    // All of them: before the work and before the ticket closes. Whose tests fail is known by the labels, "" is nobody's.
    for (auto all : {svc.build_and_test({}), svc.check_project(), svc.all_tests({"ring.fast"})}) {
      REQUIRE(all);
      CHECK_FALSE(all->ok);
      CHECK_FALSE(all->alone);
      REQUIRE_MESSAGE(all->blocks.size() == 2, all->text);
      CHECK(all->blocks[0].block.empty());
      CHECK(all->blocks[0].failures == std::vector<std::string>{"unit: smoke"});
      CHECK(all->blocks[1].block == "player");
    }
  }
  // The labels are no names of blocks: the tests run as a whole, and what would run fewer is said.
  test::write(d / "CMakeLists.txt",
              "cmake_minimum_required(VERSION 3.20)\nproject(own NONE)\nenable_testing()\n"
              "add_test(NAME one COMMAND ${CMAKE_COMMAND} -E echo one)\nadd_test(NAME two COMMAND ${CMAKE_COMMAND} -E echo two)\n"
              "set_tests_properties(one PROPERTIES LABELS slow)\n");
  build::TestService svc(d.path(), cfg);
  const auto r = svc.build_and_test({"ring.fast"});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK_MESSAGE(r->ok, r->text);
  CHECK_FALSE(r->alone);
  CHECK(base::contains(r->text, "out of 2"));
  CHECK(base::contains(r->text, "run as a whole"));
  CHECK(base::contains(r->text, "[test] block_command"));
}

TEST_CASE("testing: the tests of one block run alone with the test runner of node (ADR 0100)") {
  if (base::find_in_path("node") == "node") return;  // none here
  test::TempDir d{"node_alone"};
  test::write(d / "project.ksl", "@project site\nlang    javascript\n");
  test::write(d / "blocks/hud/block.ksl", "@block hud\npurpose shows\nkind leaf\nthread ui\n");
  test::write(d / "blocks/hud/hud.js", "exports.hud = 1;\n");
  test::write(d / "blocks/hud/tests/unit/hud.test.js", "require('node:test').test('shows', () => { require('node:assert').equal(require('../../hud.js').hud, 1); });\n");
  test::write(d / "blocks/hud/tests/unit/screen.js", "throw new Error('a helper is no test');\n");
  test::write(d / "blocks/game/block.ksl", "@block game\npurpose runs\nkind leaf\nthread ui\n");
  test::write(d / "blocks/game/game.js", "exports.game = 1;\n");
  test::write(d / "blocks/game/tests/unit/game.test.js", "require('node:test').test('plays', () => { throw new Error('no game yet'); });\n");
  test::write(d / "blocks/bare/block.ksl", "@block bare\npurpose waits\nkind leaf\nthread ui\n");
  test::write(d / "blocks/bare/bare.js", "exports.bare = 1;\n");
  test::write(d / "package.json", "{\"scripts\": {\"test\": \"node --test \\\"blocks/**/*.test.js\\\"\"}}\n");
  project::Config cfg;
  for (const std::string command : {"npm test", "node --test --test-timeout=60000 blocks/hud/tests/unit/hud.test.js blocks/game/tests/unit/game.test.js"}) {
    CAPTURE(command);
    cfg.test_command = command;
    build::TestService svc(d.path(), cfg);
    auto r = svc.build_and_test({"hud"});
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    CHECK_MESSAGE(r->ok, r->text);
    CHECK(r->alone);
    CHECK_FALSE(base::contains(r->text, "others fail"));  // they did not run
    CHECK_FALSE(base::contains(r->text, "run as a whole"));
    CHECK(base::contains(r->text, "test files of hud: hud.test.js"));
    r = svc.build_and_test({"game"});
    REQUIRE(r);
    CHECK_FALSE(r->ok);
    CHECK_MESSAGE(base::contains(r->text, "no game yet"), r->text);
    r = svc.build_and_test({"bare"});
    REQUIRE(r);
    CHECK(r->ok);
    CHECK_MESSAGE(r->text.starts_with("tests none found of bare"), r->text);
    r = svc.all_tests({"hud"});
    REQUIRE(r);
    CHECK_FALSE(r->alone);
    CHECK_MESSAGE(base::contains(r->text, "the tests of hud pass, others fail"), r->text);
  }
}

TEST_CASE("testing: the tests of a group are those of the blocks inside it (bugs.txt 38)") {
  if (base::find_in_path("node") == "node") return;  // none here
  test::TempDir d{"group_tests"};
  test::write(d / "project.ksl", "@project site\nlang    javascript\n");
  const auto block = [&](const std::string& id, const std::string& kind, const std::string& says) {
    const auto dir = "blocks/" + base::replace_all(id, ".", "/");
    test::write(d / (dir + "/block.ksl"), "@block " + id + "\npurpose p\nkind " + kind + "\n" + (kind == "group" ? "" : "thread ui\n"));
    if (kind == "group") return;
    const auto name = project::last_segment(id);
    test::write(d / (dir + "/" + name + ".js"), "exports.x = 1;\n");
    if (!says.empty()) test::write(d / (dir + "/tests/unit/" + name + ".test.js"), "require('node:test').test('" + name + " works', () => { " + says + " });\n");
  };
  block("rules", "group", "");
  block("rules.shift", "leaf", "console.log('shift ran');");
  block("rules.deep", "group", "");
  block("rules.deep.tray", "leaf", "console.log('tray ran');");
  block("ui", "group", "");
  block("ui.hud", "leaf", "throw new Error('no screen');");
  block("art", "group", "");
  block("art.studio", "leaf", "");
  test::write(d / "tests/integration/rules/evening.test.js", "require('node:test').test('evening', () => { console.log('evening ran'); });\n");
  // One command understood word by word, one that hides what it runs, one of the project for a block.
  for (const auto& [all, one] : std::vector<std::pair<std::string, std::string>>{
           {"node --test", ""}, {"sh run_all.sh", ""}, {"node --test", "node --test {files}"}}) {
    CAPTURE(all);
    CAPTURE(one);
    test::write(d / "run_all.sh", "exec node --test\n");
    project::Config cfg;
    cfg.test_command = all;
    cfg.test_block_command = one;
    const bool hidden = all.starts_with("sh ");
    build::TestService svc(d.path(), cfg);
    auto r = svc.build_and_test({"rules"});
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    CHECK_MESSAGE(r->ok, r->text);
    CHECK(r->alone != hidden);
    CHECK_MESSAGE(!base::contains(r->text, "nothing ran"), r->text);
    CHECK_MESSAGE(base::contains(r->text, "rules.shift: shift.test.js"), r->text);
    CHECK_MESSAGE(base::contains(r->text, "rules.deep.tray: tray.test.js"), r->text);
    CHECK_MESSAGE(base::contains(r->text, hidden ? "the tests of rules pass, others fail" : "(only the tests of rules ran)"), r->text);
    // A test that fails inside is no test of others.
    r = svc.build_and_test({"ui"});
    REQUIRE(r);
    CHECK_FALSE_MESSAGE(r->ok, r->text);
    CHECK_MESSAGE(base::contains(r->text, "no screen"), r->text);
    if (hidden) continue;
    r = svc.build_and_test({"art"});
    REQUIRE(r);
    CHECK_MESSAGE(r->text.starts_with("tests none found of art: nothing ran"), r->text);
  }
}

TEST_CASE("testing: a project says itself how the tests of one block run (ADR 0100)") {
  test::TempDir d{"block_command"};
  test::write(d / "project.ksl", "@project site\nlang    typescript\n");
  test::write(d / "blocks/hud/block.ksl", "@block hud\npurpose shows\nkind leaf\nthread ui\n");
  test::write(d / "blocks/hud/hud.ts", "export const hud = 1;\n");
  test::write(d / "blocks/hud/tests/unit/hud.spec.ts", "\n");
  test::write(d / "blocks/bare/block.ksl", "@block bare\npurpose waits\nkind leaf\nthread ui\n");
  test::write(d / "blocks/bare/bare.ts", "export const bare = 1;\n");
  test::write(d / "src/old/player.ts", "export const player = 1;\n");
  test::write(d / "src/old/view.ts", "export const view = 1;\n");
  test::write(d / "blocks/player/block.ksl", "@block player\npurpose plays\nkind leaf\nthread ui\nfiles src/old/player.ts src/old/view.ts\n");
  project::Config cfg;
  cfg.test_command = "echo every test";
  cfg.test_block_command = "echo run {block} in {dir}: {files}";
  build::TestService svc(d.path(), cfg);
  auto r = svc.build_and_test({"hud"});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK(r->ok);
  CHECK(r->alone);
  CHECK_MESSAGE(base::contains(r->text, "run hud in blocks/hud: blocks/hud/tests/unit/hud.spec.ts"), r->text);
  CHECK_FALSE(base::contains(r->text, "every test"));
  r = svc.build_and_test({"bare"});  // it needs files and has none
  REQUIRE(r);
  CHECK_MESSAGE(r->text.starts_with("tests none found of bare"), r->text);
  r = svc.build_and_test({"player"});  // imported: its tests may lie anywhere
  REQUIRE(r);
  CHECK_FALSE(r->alone);
  CHECK_MESSAGE(base::contains(r->text, "every test"), r->text);
  r = svc.build_and_test({});
  REQUIRE(r);
  CHECK_MESSAGE(base::contains(r->text, "every test"), r->text);
  // Without files in it the command is asked for each block, one after another; what fails in one of them is no success of the other.
  cfg.test_block_command = shell("echo run {block} in {dir}; test {block} != hud", "echo run {block} in {dir}& if {block}==hud exit 1");
  r = svc.build_and_test({"hud", "player"});
  REQUIRE(r);
  CHECK_FALSE(r->ok);
  CHECK(r->alone);
  CHECK_MESSAGE(base::contains(r->text, "run player in src/old"), r->text);
  CHECK_MESSAGE(base::contains(r->text, "FAILED (exit 1)"), r->text);
}

TEST_CASE("testing: the build of one block's check builds that block, not the errors of another block (ADR 0083)") {
  // The platformer (Test_game, T-0006): every worker's fix was refused because the whole project's build failed on
  // the other blocks the ticket had not reached yet.
  test::TempDir d{"two_leaves"};
  test::write(d / "project.ksl", "@project two\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  test::write(d / "blocks/good/block.ksl", "@block good\npurpose adds\nkind leaf\nthread main\nfn add(a: int, b: int) -> int\n");
  test::write(d / "blocks/good/api/good.hpp", "#pragma once\nnamespace good { int add(int a, int b); }\n");
  test::write(d / "blocks/good/impl/good.cpp", "#include \"good.hpp\"\nnamespace good { int add(int a, int b) { return a + b; } }\n");
  test::write(d / "blocks/good/tests/unit/test_good.cpp",
              "#include <doctest/doctest.h>\n#include \"good.hpp\"\nTEST_CASE(\"add\") { CHECK(good::add(2, 3) == 5); }\n");
  test::write(d / "blocks/broken/block.ksl", "@block broken\npurpose fails\nkind leaf\nthread main\nfn f() -> int\n");
  test::write(d / "blocks/broken/api/broken.hpp", "#pragma once\nnamespace broken { int f(); }\n");
  test::write(d / "blocks/broken/impl/broken.cpp", "#include \"broken_missing.hpp\"\nnamespace broken { int f() { return 1; } }\n");
  project::Config cfg;
  build::TestService svc(d.path(), cfg);
  auto good = svc.build_and_test({"good"});
  REQUIRE_MESSAGE(good, (good ? "" : good.error().message));
  CHECK_MESSAGE(good->build_ok, good->text);
  CHECK_MESSAGE(good->ok, good->text);
  auto broken = svc.build_and_test({"broken"});
  REQUIRE(broken);
  CHECK_FALSE(broken->build_ok);
  CHECK_MESSAGE(base::contains(broken->text, "broken_missing.hpp"), broken->text);
  auto all = svc.build_and_test({});  // the project as a whole still shows every error
  REQUIRE(all);
  CHECK_FALSE(all->build_ok);
}

TEST_CASE("testing: beside C++ the tests of a block in another language run too (T-0022)") {
  test::TempDir d{"beside"};
  test::write(d / "project.ksl", "@project two\nlang    cpp python javascript rust\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  const auto card = [&](const std::string& id, const std::string& more = "") { test::write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose p\nkind leaf\nthread main\n" + more); };
  card("ring", "fn f() -> int\n");
  test::write(d / "blocks/ring/api/ring.hpp", "#pragma once\nnamespace ring { int f(); }\n");
  test::write(d / "blocks/ring/impl/ring.cpp", "#include \"ring.hpp\"\nnamespace ring { int f() { return 1; } }\n");
  test::write(d / "blocks/ring/tests/unit/test_ring.cpp", "#include <doctest/doctest.h>\n#include \"ring.hpp\"\nTEST_CASE(\"one\") { CHECK(ring::f() == 1); }\n");
  const bool python = base::find_in_path("python3") != "python3", node = base::find_in_path("node") != "node";
  card("cache");
  test::write(d / "blocks/cache/cache.py", "def get():\n    return 1\n");
  test::write(d / "blocks/cache/tests/unit/test_cache.py",
              "import unittest\nfrom blocks.cache.cache import get\n\nclass Cache(unittest.TestCase):\n    def test_get(self):\n        self.assertEqual(get(), 1)\n\n"
              "    def test_again(self):\n        self.assertEqual(get() + get(), 2)\n");
  card("page");
  test::write(d / "blocks/page/page.js", "module.exports = { size: () => 2 };\n");
  test::write(d / "blocks/page/tests/unit/page.test.js", "const { test } = require('node:test');\nconst { size } = require('../../page.js');\ntest('the size', () => require('node:assert').equal(size(), 2));\n");

  card("later", "lang python\nfn g() -> int\n");  // nothing is written of it yet
  const project::Config plain;
  build::TestService svc(d.path(), plain);
  const auto of = [](const build::TestRun& r, const std::string& id) -> const build::BlockTests* {
    const auto it = std::ranges::find(r.blocks, id, &build::BlockTests::block);
    return it == r.blocks.end() ? nullptr : &*it;
  };
  auto all = svc.check_project();
  REQUIRE_MESSAGE(all, (all ? "" : all.error().message));
  CAPTURE(all->text);
  CHECK(all->ok);
  REQUIRE(of(*all, "ring") != nullptr);
  CHECK(of(*all, "ring")->unit.pass == 1);
  if (python) {
    REQUIRE(of(*all, "cache") != nullptr);
    CHECK(of(*all, "cache")->unit.pass == 2);
    CHECK(of(*all, "cache")->unit.total == 2);
    CHECK(base::contains(all->text, "tests cache unit 2/2"));
  }
  if (node) {
    REQUIRE(of(*all, "page") != nullptr);
    CHECK(of(*all, "page")->unit.total == 1);
  }

  // One of them alone: neither the build of the others nor their tests.
  test::write(d / "blocks/ring/impl/ring.cpp", "#include \"gone.hpp\"\n");
  if (python) {
    test::write(d / "blocks/cache/cache.py", "def get():\n    return 3\n");
    auto one = svc.build_and_test({"cache"});
    REQUIRE_MESSAGE(one, (one ? "" : one.error().message));
    CAPTURE(one->text);
    CHECK(one->build_ok);
    CHECK_FALSE(one->ok);
    REQUIRE(one->blocks.size() == 1);
    CHECK(one->blocks[0].block == "cache");
    CHECK(one->blocks[0].unit.total == 2);
    CHECK(one->blocks[0].unit.pass == 0);
    CHECK(base::contains(base::join(one->blocks[0].failures, "\n"), "test_get"));
    const auto kept = project::StateStore(d.path()).load();  // as of every other block
    REQUIRE(kept);
    REQUIRE(kept->tests.contains("cache"));
    CHECK(kept->tests.at("cache").unit.total == 2);
    test::write(d / "blocks/cache/cache.py", "def get():\n    return 1\n");
    one = svc.build_and_test({"cache"});
    REQUIRE(one);
    CHECK_MESSAGE(one->ok, one->text);
  }

  // What nobody can run is said, and is not called tested.
  card("lexer");
  test::write(d / "blocks/lexer/lexer.rs", "pub fn f() -> i32 { 1 }\n");
  test::write(d / "blocks/lexer/tests/unit/lexer_test.rs", "#[test]\nfn one() { assert_eq!(1, 1); }\n");
  auto unknown = svc.build_and_test({"lexer"});
  REQUIRE_MESSAGE(unknown, (unknown ? "" : unknown.error().message));
  CHECK_MESSAGE(base::contains(unknown->text, "NOT TESTED: lexer"), unknown->text);
  CHECK_MESSAGE(base::contains(unknown->text, "[test] command in karkas.toml"), unknown->text);
  CHECK(unknown->untested);

  // The project's own command for them, whatever it is.
  project::Config cfg;
  cfg.test_command = "echo ran the lexer; exit 3";
  build::TestService own(d.path(), cfg);
  auto told = own.build_and_test({"lexer"});
  REQUIRE(told);
  CHECK_FALSE(told->ok);
  CHECK_MESSAGE(base::contains(told->text, "ran the lexer"), told->text);
}

namespace {

// A project in C++ and others, as Karkas builds it with CMake.
struct Beside {
  test::TempDir d{"beside_more"};
  project::Config cfg;
  Beside() { test::write(d / "project.ksl", "@project two\nlang    cpp python javascript\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n"); }
  void card(const std::string& dir, const std::string& more) {
    test::write(d / ("blocks/" + dir + "/block.ksl"), "@block " + base::replace_all(dir, "/", ".") + "\npurpose p\nthread main\n" + more);
  }
  void file(const std::string& at, const std::string& text) { test::write(d / ("blocks/" + at), text); }
  build::TestRun run(const std::vector<std::string>& blocks) {
    auto r = build::TestService(d.path(), cfg).build_and_test(blocks);
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    return *r;
  }
  // "gen unit 1/2", a line for each entry
  static std::string counts(const build::TestRun& r) {
    std::string out;
    for (const auto& b : r.blocks) out += fmt::format("{} unit {}/{}{}\n", b.block, b.unit.pass, b.unit.total, b.failures.empty() ? "" : " failing");
    return out;
  }
};

const std::string kPyTest = "import unittest\n\nclass T(unittest.TestCase):\n";

}  // namespace

TEST_CASE("testing: a block whose tests are in C++ is built and tested with them, whatever else lies in it (T-0022)") {
  Beside p;
  const bool python = base::find_in_path("python3") != "python3";
  p.card("gen", "kind leaf\nfn x() -> int\n");
  p.file("gen/impl/gen.py", "print(1)\n");
  p.file("gen/tests/unit/test_x.cpp", "#include <doctest/doctest.h>\nTEST_CASE(\"x\") { CHECK(1 == 2); }\n");
  auto r = p.run({"gen"});
  CHECK_MESSAGE(!r.ok, r.text);
  CHECK(Beside::counts(r) == "gen unit 0/1 failing\n");
  if (!python) return;

  // Tests of both languages are those of one block: one answer, and it is kept so.
  p.file("gen/tests/unit/test_s.py", kPyTest + "    def test_s(self):\n        pass\n");
  for (const bool alone : {true, false}) {
    r = p.run(alone ? std::vector<std::string>{"gen"} : std::vector<std::string>{});
    CHECK_MESSAGE(!r.ok, r.text);
    CHECK(Beside::counts(r) == "gen unit 1/2 failing\n");
    CHECK_MESSAGE(base::contains(r.text, "tests gen unit 1/2"), r.text);
    const auto kept = project::StateStore(p.d.path()).load();
    REQUIRE(kept);
    REQUIRE(kept->tests.contains("gen"));
    CHECK(kept->tests.at("gen").unit.pass == 1);
    CHECK(kept->tests.at("gen").unit.total == 2);
  }

  // The card says Python, its C++ does not make the Python tests somebody else's.
  p.card("mixed", "kind leaf\nlang python\nfn y() -> int\n");
  p.file("mixed/api/mixed.hpp", "#pragma once\nnamespace mixed { int y(); }\n");
  p.file("mixed/impl/mixed.cpp", "#include \"mixed.hpp\"\nnamespace mixed { int y() { return 1; } }\n");
  p.file("mixed/tests/unit/test_y.cpp", "#include <doctest/doctest.h>\nTEST_CASE(\"y\") { CHECK(1 == 1); }\n");
  p.file("mixed/tests/unit/test_t.py", kPyTest + "    def test_t(self):\n        self.assertEqual(1, 2)\n");
  r = p.run({"mixed"});
  CHECK(Beside::counts(r) == "mixed unit 1/2 failing\n");

  // A group of blocks in Python waits for no C++: another block does not compile.
  p.card("tools", "kind group\n");
  p.card("tools/make", "kind leaf\n");
  p.file("tools/make/make.py", "x = 1\n");
  p.file("tools/make/tests/unit/test_make.py", kPyTest + "    def test_m(self):\n        pass\n");
  p.card("tools/later", "kind leaf\nlang python\n");  // nothing is written of it yet
  p.file("gen/impl/gen.cpp", "#include \"gone.hpp\"\n");
  r = p.run({"tools"});
  CHECK_MESSAGE(r.ok, r.text);
  CHECK(Beside::counts(r) == "tools.make unit 1/1\n");
  // Asked together with the broken one it was not built, and did not fail to build either.
  r = p.run({"gen", "tools.make"});
  CHECK_FALSE(r.build_ok);
  const auto kept = project::StateStore(p.d.path()).load();
  REQUIRE(kept);
  CHECK(kept->tests.at("gen").build_failed);
  CHECK_FALSE(kept->tests.at("tools.make").build_failed);
  // A header among the data of its tests is nothing CMake has a target for.
  Beside q;
  if (base::find_in_path("python3") != "python3") {
    q.card("cache", "kind leaf\nlang python\n");
    q.file("cache/cache.py", "x = 1\n");
    q.file("cache/tests/unit/test_cache.py", kPyTest + "    def test_a(self):\n        pass\n");
    q.file("cache/tests/unit/data/sample.h", "int sample;\n");
    q.file("cache/tests/mocks/m.hpp", "int m;\n");
    q.card("ring", "kind leaf\n");
    q.file("ring/api/ring.hpp", "#pragma once\nint ring();\n");
    q.file("ring/impl/ring.cpp", "this does not compile\n");
    r = q.run({"cache"});
    CHECK_MESSAGE(Beside::counts(r) == "cache unit 1/1\n", r.text);
  }
}

TEST_CASE("testing: beside C++ the numbers are those of the runner, not what the tests print, and what did not run did not pass (T-0022)") {
  Beside p;
  if (base::find_in_path("python3") != "python3") {
    p.card("cache", "kind leaf\n");
    p.file("cache/cache.py", "x = 1\n");
    const std::string at = "cache/tests/unit/test_cache.py";
    const std::string two = "    def test_a(self):\n        self.assertEqual(1, 2)\n\n    def test_b(self):\n        pass\n";
    p.file(at, "import atexit\natexit.register(lambda: print('40 passed'))\n" + kPyTest + two);
    auto r = p.run({"cache"});
    CHECK_MESSAGE(!r.ok, r.text);
    CHECK(Beside::counts(r) == "cache unit 1/2 failing\n");
    // ctest in any dress knows nothing of these.
    for (const char* c : {"ctest --test-dir build; echo done", "ctest --test-dir build | cat", "timeout 50 ctest --test-dir build", "cmake --build build && ctest || true",
                          "ctest --test-dir build 2>&1 | tail -5", "ctest --test-dir build > /dev/null 2>&1", "ctest -E 'a|b'", "(cd build && ctest)", "if ctest; then echo ok; fi", "sh -c \"cd build && ctest\"",
                          ". ./env.sh && ctest", "cmake --build build --target test", "ctest -E \"slow;x\" && echo", "ninja -C build test", "QUIET=1 ctest &> log.txt"}) {
      p.cfg.test_command = c;
      r = p.run({"cache"});
      CHECK_MESSAGE(Beside::counts(r) == "cache unit 1/2 failing\n", c << "\n" << r.text);
    }
    p.cfg.test_command.clear();

    p.file(at, kPyTest + "    @unittest.skip('later')\n    def test_a(self):\n        pass\n");
    r = p.run({"cache"});
    CHECK_MESSAGE(r.untested, r.text);
    CHECK(Beside::counts(r).empty());
    CHECK_MESSAGE(base::contains(r.text, "NOT TESTED: cache"), r.text);
    CHECK_MESSAGE(base::contains(r.text, "skipped"), r.text);
    REQUIRE(r.not_tested.contains("cache"));
    CHECK(r.not_tested.at("cache") == "all its tests are skipped");

    if (base::find_in_path("pytest") == "pytest") {
      // What a program the tests start leaves without an end of line is no part of the sum.
      p.file(at, "import subprocess, sys\n" + kPyTest + "    def test_a(self):\n        subprocess.run([sys.executable, '-c', \"import sys; sys.stdout.write('progress 100')\"])\n");
      r = p.run({"cache"});
      CHECK_MESSAGE(Beside::counts(r) == "cache unit 1/1\n", r.text);
      p.file(at, "import subprocess, sys\n" + kPyTest + "    def test_a(self):\n        subprocess.run([sys.executable, '-c', \"print('1' * 9000000)\"])\n");
      r = p.run({"cache"});
      CHECK_MESSAGE(Beside::counts(r) == "cache unit 1/1\n", base::truncate_utf8(r.text, 500));
      // One part of a test that is left out leaves the others.
      p.file(at, kPyTest + "    def test_a(self):\n        for i in range(3):\n            with self.subTest(i=i):\n                if i == 1:\n                    self.skipTest('not here')\n");
      r = p.run({"cache"});
      CHECK_MESSAGE(Beside::counts(r) == "cache unit 1/1\n", r.text);
      // What goes before the tests of a class, a test nobody awaits and one in a class within a class.
      p.file(at, kPyTest + "    @classmethod\n    def setUpClass(cls):\n        cls.n = 3\n\n    def test_a(self):\n        self.assertEqual(self.n, 3)\n\n\n"
                     "class Broken(unittest.TestCase):\n    @classmethod\n    def setUpClass(cls):\n        raise RuntimeError('no server')\n\n    def test_b(self):\n        pass\n\n\n"
                     "class Later(unittest.TestCase):\n    @classmethod\n    def setUpClass(cls):\n        raise unittest.SkipTest('later')\n\n    def test_c(self):\n        pass\n\n\n"
                     "class TestOuter:\n    class TestInner:\n        def test_d(self):\n            assert 1 == 2\n");
      r = p.run({"cache"});
      CHECK_MESSAGE(Beside::counts(r) == "cache unit 1/3 failing\n", r.text);
      CHECK_MESSAGE(base::contains(r.text, "no server"), r.text);
      CHECK_MESSAGE(base::contains(r.text, "TestOuter::TestInner::test_d"), r.text);
      p.file(at, "async def test_a():\n    assert False\n\n\ndef test_b():\n    yield 1\n    assert False\n\n\ndef test_c():\n    pass\n");
      r = p.run({"cache"});
      CHECK_MESSAGE(Beside::counts(r) == "cache unit 1/3 failing\n", r.text);
      p.file(at, "def setup_module():\n    global n\n    n = 3\n\n\ndef setup_function(function):\n    global m\n    m = function.__name__\n\n\ndef test_a():\n    assert (n, m) == (3, 'test_a')\n\n\n"
                     "class TestC:\n    def test_b(self):\n        assert n == 3\n");
      r = p.run({"cache"});
      CHECK_MESSAGE(Beside::counts(r) == "cache unit 2/2\n", r.text);
      // What a class or a module makes ready is made once for all its tests, and put away behind the last.
      p.file(at, "import unittest\nlog = []\n\n\ndef setup_module():\n    log.append('module')\n\n\n"
                     "class A(unittest.TestCase):\n    @classmethod\n    def setUpClass(cls):\n        log.append('A')\n        cls.seen = []\n\n    @classmethod\n    def tearDownClass(cls):\n        log.append('end A')\n\n"
                     "    def test_1(self):\n        self.seen.append(1)\n\n    def test_2(self):\n        self.assertEqual(self.seen, [1])\n\n\n"
                     "class TestB:\n    @classmethod\n    def setup_class(cls):\n        log.append('B')\n        cls.seen = []\n\n    def teardown_class(self):\n        log.append('end B')\n\n"
                     "    def test_1(self):\n        self.seen.append(1)\n\n    def test_2(self):\n        assert self.seen == [1]\n\n\n"
                     "class TestC:\n    def test_log(self):\n        assert log == ['module', 'A', 'end A', 'B', 'end B']\n\n\n"
                     "class Helper(unittest.TestCase):\n    __test__ = False\n\n    def test_no(self):\n        self.fail()\n\n\n"
                     "class One(unittest.TestCase):\n    def runTest(self):\n        self.assertEqual(1, 2)\n");
      r = p.run({"cache"});
      CHECK_MESSAGE(Beside::counts(r) == "cache unit 5/6 failing\n", r.text);
      CHECK_MESSAGE(base::contains(r.text, "One::runTest"), r.text);
      // One that cannot be made ready or put away is a failure of its tests, of the last one.
      p.file(at, kPyTest + "    @classmethod\n    def tearDownClass(cls):\n        raise RuntimeError('still open')\n\n    def test_a(self):\n        pass\n\n    def test_b(self):\n        pass\n\n\n"
                     "class TestB:\n    @classmethod\n    def setup_class(cls):\n        raise RuntimeError('no server')\n\n    def test_1(self):\n        pass\n\n    def test_2(self):\n        pass\n");
      r = p.run({"cache"});
      CHECK_MESSAGE(Beside::counts(r) == "cache unit 1/4 failing\n", r.text);
      CHECK_MESSAGE(base::contains(r.text, "still open"), r.text);
      CHECK_MESSAGE(base::contains(r.text, "no server"), r.text);
      p.file(at, "import unittest\nraise unittest.SkipTest('not on this system')\n");
      r = p.run({"cache"});
      CHECK_MESSAGE(base::contains(r.text, "NOT TESTED: cache"), r.text);

      // Karkas' own runner always says its sum.
      p.file(at, "import os\n" + kPyTest + "    def test_a(self):\n        os._exit(0)\n\n    def test_b(self):\n        self.assertEqual(1, 2)\n");
      r = p.run({"cache"});
      CHECK_MESSAGE(!r.ok, r.text);
      CHECK(Beside::counts(r) == "cache unit 0/1 failing\n");
    }
#ifndef _WIN32
    std::filesystem::remove(p.d / ("blocks/" + at));
    p.file("cache/tests/unit/test_it's.py", kPyTest + two);
    r = p.run({"cache"});
    CHECK_MESSAGE(Beside::counts(r) == "cache unit 1/2 failing\n", r.text);
#endif
  }
  if (base::find_in_path("node") != "node") {
    p.card("page", "kind leaf\n");
    p.file("page/page.js", "module.exports = {};\n");
    const std::string at = "page/tests/unit/page.test.js", head = "const { test } = require('node:test');\n";
    p.file(at, head + "test('a', () => console.log('12 passed in 1s'));\ntest('b', () => { throw new Error('no'); });\n");
    auto r = p.run({"page"});
    CHECK_MESSAGE(Beside::counts(r) == "page unit 1/2 failing\n", r.text);
    p.file(at, head + "test('a', { skip: true }, () => {});\n");
    r = p.run({"page"});
    CHECK_MESSAGE(r.untested, r.text);
    CHECK_MESSAGE(base::contains(r.text, "NOT TESTED: page"), r.text);
  }
}

TEST_CASE("testing: the check of the whole project goes on after errors, names the broken blocks and runs the tests of the others (ADR 0085)") {
  test::TempDir d{"whole"};
  test::write(d / "project.ksl", "@project three\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  for (const std::string id : {"a", "b", "good"}) {
    test::write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose p\nkind leaf\nthread main\nfn f() -> int\n");
    test::write(d / ("blocks/" + id + "/api/" + id + ".hpp"), "#pragma once\nnamespace " + id + " { int f(); }\n");
    test::write(d / ("blocks/" + id + "/impl/" + id + ".cpp"), "#include \"" + std::string(id == "good" ? "good" : id + "_missing") +
                                                                   ".hpp\"\nnamespace " + id + " { int f() { return 1; } }\n");
  }
  test::write(d / "blocks/good/tests/unit/test_good.cpp",
              "#include <doctest/doctest.h>\n#include \"good.hpp\"\nTEST_CASE(\"one\") { CHECK(good::f() == 1); }\n"
              "TEST_CASE(\"two\") { CHECK(good::f() == 2); }\n");
  project::Config cfg;
  build::TestService svc(d.path(), cfg);
  ::setenv("CMAKE_BUILD_PARALLEL_LEVEL", "1", 1);  // one job: without going on after errors only the first block is known
  auto r = svc.check_project();
  ::unsetenv("CMAKE_BUILD_PARALLEL_LEVEL");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK_FALSE(r->build_ok);
  CHECK_FALSE(r->ok);
  CHECK(r->broken == std::vector<std::string>{"a", "b"});  // both, not only the first
  CHECK_MESSAGE(r->errors.size() == 2, base::join(r->errors, "\n"));
  REQUIRE(r->blocks.size() == 1);  // what was built is tested
  CHECK(r->blocks[0].block == "good");
  CHECK(r->blocks[0].failures.size() == 1);
  CHECK_MESSAGE(base::contains(r->text, "a_missing.hpp"), r->text);
  CHECK_MESSAGE(base::contains(r->text, "two"), r->text);

  test::write(d / "blocks/a/impl/a.cpp", "#include \"a.hpp\"\nnamespace a { int f() { return 1; } }\n");
  test::write(d / "blocks/b/impl/b.cpp", "#include \"b.hpp\"\nnamespace b { int f() { return 1; } }\n");
  test::write(d / "blocks/good/tests/unit/test_good.cpp",
              "#include <doctest/doctest.h>\n#include \"good.hpp\"\nTEST_CASE(\"one\") { CHECK(good::f() == 1); }\n");
  r = svc.check_project();
  REQUIRE(r);
  CHECK_MESSAGE(r->ok, r->text);
  CHECK(r->broken.empty());
  CHECK(r->errors.empty());
}

namespace {

// Imported code with a CMakeLists.txt of its own, and blocks of Karkas' own written beside it.
void beside_project(const test::TempDir& d) {
  own_project(d);
  const auto block = [&](const std::string& name, const std::string& links, const std::string& api, const std::string& impl) {
    test::write(d / ("blocks/" + name + "/block.ksl"), fmt::format("@block {0}\npurpose {0} of the game\nkind leaf\nthread any\nest S\n{1}", name, links));
    test::write(d / ("blocks/" + name + "/api/" + name + ".hpp"), "#pragma once\n" + api);
    test::write(d / ("blocks/" + name + "/impl/" + name + ".cpp"), impl);
  };
  block("quests", "fn next() -> int\n", "namespace quests {\nint next();\n}\n", "#include \"quests.hpp\"\nnamespace quests {\nint next() { return 1; }\n}\n");
  block("house", "fn enter() -> int\ncall quests:next\n", "namespace house {\nint enter();\n}\n",
        "#include \"house.hpp\"\n#include \"quests.hpp\"\nnamespace house {\nint enter() { return quests::next(); }\n}\n");
}

void game_of(const test::TempDir& d, const std::string& sources) {
  test::write(d / "CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(own CXX)\nadd_executable(app src/main.cpp " + sources +
                                        ")\ntarget_include_directories(app PRIVATE blocks/quests/api blocks/house/api)\n");
}

using Blocks = std::vector<std::string>;

}  // namespace

TEST_CASE("testing: a build that leaves a block out has not shown that it compiles (bugs.txt 32)") {
  // Four new blocks of a game were reported done on the word of "build ok": the CMakeLists.txt named none of their files. They included
  // headers that are nowhere, and the code they were to take over was deleted from its old place.
  test::TempDir d{"leftout"};
  beside_project(d);
  const auto cmake = test::read(d / "CMakeLists.txt");
  project::Config cfg;
  build::TestService svc(d.path(), cfg);
  for (const bool only_build : {true, false}) {
    CAPTURE(only_build);
    const auto r = svc.build_and_test({"house"}, only_build);
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    CHECK_MESSAGE(r->ok, r->text);  // it compiles by itself, with the api/ of the block it uses
    CHECK_MESSAGE(base::contains(r->text, "NOT IN THE PROGRAM: no target of the project's CMakeLists.txt compiles house."), r->text);
    CHECK(base::contains(r->text, "Karkas compiled what was asked for by itself"));
  }
  test::write(d / "blocks/house/impl/house.cpp", "#include \"house.hpp\"\n#include \"quests.h\"\nnamespace house {\nint enter() { return quests::next(); }\n}\n");
  const auto bad = svc.build_and_test({"house"}, true);
  REQUIRE(bad);
  CHECK_FALSE(bad->build_ok);
  CHECK_FALSE(bad->ok);
  CHECK(bad->broken == Blocks{"house"});
  CHECK_MESSAGE(base::contains(bad->build_summary, "blocks/house/impl/house.cpp:2:10: fatal error: quests.h"), bad->build_summary);
  CHECK(base::contains(bad->text, "NOT IN THE PROGRAM"));
  // Another block is not at fault, and the project as its people build it is as it was.
  const auto other = svc.build_and_test({"quests"}, true);
  REQUIRE(other);
  CHECK_MESSAGE(other->build_ok, other->text);
  const auto all = svc.check_project();
  REQUIRE(all);
  CHECK(all->build_ok);
  CHECK_MESSAGE(base::contains(all->text, "compiles house, quests."), all->text);
  CHECK(test::read(d / "CMakeLists.txt") == cmake);
  // Named by the build, nothing is said of it any more; nor of a file that another one includes.
  test::write(d / "blocks/house/impl/house.cpp", "#include \"house.hpp\"\n#include \"../../quests/impl/quests.cpp\"\nnamespace house {\nint enter() { return quests::next(); }\n}\n");
  game_of(d, "blocks/house/impl/house.cpp");
  const auto in = svc.check_project();
  REQUIRE(in);
  CHECK_MESSAGE(in->build_ok, in->text);
  CHECK_FALSE_MESSAGE(base::contains(in->text, "NOT IN THE PROGRAM"), in->text);
}

TEST_CASE("testing: a build of the project's own names the blocks that stop it (bugs.txt 34)") {
  // Whoever repaired one of four broken blocks failed for the three others, and a stronger model after them.
  test::TempDir d{"whose"};
  beside_project(d);
  game_of(d, "blocks/quests/impl/quests.cpp blocks/house/impl/house.cpp");
  project::Config cfg;
  build::TestService svc(d.path(), cfg);
  const auto house = d / "blocks/house/impl/house.cpp";
  const auto good = test::read(house);
  SUBCASE("a file that does not compile") {
    test::write(house, "#include \"house.hpp\"\nnamespace house {\nint enter() { return missing_name; }\n}\n");
    const auto r = svc.build_and_test({"quests"}, true);
    REQUIRE(r);
    CHECK_FALSE(r->build_ok);
    CHECK_FALSE(r->ok);
    CHECK(r->broken == Blocks{"house"});
    CHECK_MESSAGE(base::contains(r->text, "quests compiles; what fails is in house"), r->text);
    const auto own = svc.build_and_test({"house"}, true);
    REQUIRE(own);
    CHECK(own->broken == Blocks{"house"});
    CHECK_FALSE(base::contains(own->text, "house compiles"));
  }
  SUBCASE("every one of them, whichever the build came to first") {
    test::write(house, "int enter() { return missing_name; }\n");
    test::write(d / "blocks/quests/impl/quests.cpp", "int next() { return missing_too; }\n");
    const auto all = svc.check_project();
    REQUIRE(all);
    CHECK(all->broken == Blocks{"house", "quests"});
    CHECK_FALSE(all->ok);
    for (const char* b : {"house", "quests"}) {
      const auto r = svc.build_and_test({b}, true);
      REQUIRE(r);
      CHECK_MESSAGE(std::ranges::contains(r->broken, b), b);
      CHECK_MESSAGE(base::contains(r->build_summary, std::string("blocks/") + b + "/impl/"), r->build_summary);
    }
  }
  SUBCASE("a function that is nowhere: who calls it and who promises it") {
    test::write(d / "blocks/quests/impl/quests.cpp", "#include \"quests.hpp\"\nnamespace quests {\nint other() { return 1; }\n}\n");
    test::write(d / "src/main.cpp", "#include \"house.hpp\"\nint main() { return house::enter(); }\n");
    const auto r = svc.build_and_test({"quests"}, true);
    REQUIRE(r);
    CHECK_FALSE(r->build_ok);
    CHECK_MESSAGE((r->broken == Blocks{"house", "quests"}), r->text);
    CHECK_FALSE(base::contains(r->text, "quests compiles"));
  }
  SUBCASE("a function that is missing because no target compiles its block is not the fault of that block") {
    game_of(d, "blocks/house/impl/house.cpp");
    test::write(d / "src/main.cpp", "#include \"house.hpp\"\nint main() { return house::enter(); }\n");
    const auto r = svc.build_and_test({"quests"}, true);
    REQUIRE(r);
    CHECK_FALSE(r->build_ok);
    CHECK_MESSAGE((r->broken == Blocks{"house"}), r->text);
    CHECK_MESSAGE(base::contains(r->text, "quests compiles; what fails is in house"), r->text);
    CHECK_MESSAGE(base::contains(r->text, "NOT IN THE PROGRAM: no target of the project's CMakeLists.txt compiles quests."), r->text);
    const auto caller = svc.build_and_test({"house"}, true);  // nor when another one is asked about
    REQUIRE(caller);
    CHECK_MESSAGE((caller->broken == Blocks{"house"}), caller->text);
    CHECK_FALSE(base::contains(caller->text, "NOT IN THE PROGRAM"));
    test::write(d / "blocks/quests/impl/quests.cpp", "int next() { return missing_name; }\n");
    const auto bad = svc.build_and_test({"quests"}, true);
    REQUIRE(bad);
    CHECK_MESSAGE((bad->broken == Blocks{"house", "quests"}), bad->text);
  }
  SUBCASE("a CMakeLists.txt that does not configure is nobody's") {
    test::write(d / "CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(own CXX)\nadd_executable(app src/gone.cpp)\n");
    const auto r = svc.build_and_test({"quests"}, true);
    REQUIRE(r);
    CHECK_FALSE(r->build_ok);
    CHECK(r->broken.empty());
  }
}

TEST_CASE("testing: a unity build compiles the files it takes together, and names decide by themselves (bugs.txt 32)") {
  test::TempDir d{"unity"};
  beside_project(d);
  game_of(d, "blocks/house/impl/house.cpp blocks/quests/impl/quests.cpp");
  project::Config cfg;
  cfg.cmake_args = "-DCMAKE_UNITY_BUILD=ON";
  build::TestService svc(d.path(), cfg);
  const auto all = svc.check_project();
  REQUIRE(all);
  CHECK_MESSAGE(all->build_ok, all->text);
  CHECK_FALSE_MESSAGE(base::contains(all->text, "NOT IN THE PROGRAM"), all->text);
  test::write(d / "blocks/house/impl/house.cpp", "#include \"house.hpp\"\nnamespace house {\nint enter() { return missing_name; }\n}\n");
  const auto r = svc.build_and_test({"quests"}, true);
  REQUIRE(r);
  CHECK_MESSAGE((r->broken == Blocks{"house"}), r->text);
  CHECK(base::contains(r->text, "quests compiles; what fails is in house"));
  // "warehouse.cpp" is not "house.cpp".
  test::write(d / "blocks/house/impl/house.cpp", "#include \"house.hpp\"\nnamespace house {\nint enter() { return 1; }\n}\n");
  test::write(d / "blocks/quests/impl/warehouse.cpp", "int goods() { return 1; }\n");
  test::write(d / "blocks/quests/impl/quests.cpp", "#include \"warehouse.cpp\"\n#include \"quests.hpp\"\nnamespace quests {\nint next() { return goods(); }\n}\n");
  game_of(d, "blocks/quests/impl/quests.cpp");
  const auto left = svc.check_project();
  REQUIRE(left);
  CHECK_MESSAGE(base::contains(left->text, "compiles house."), left->text);
}

TEST_CASE("testing: ctest that finds no test has not said that they pass (bugs.txt 32)") {
  test::TempDir d{"notests"};
  own_project(d);
  project::Config cfg;
  cfg.test_command = "ctest --test-dir build --output-on-failure";
  build::TestService svc(d.path(), cfg);
  const auto r = svc.build_and_test({});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK(r->ok);  // a project may have none
  CHECK_MESSAGE(base::contains(r->text, "NOTHING WAS TESTED: ctest --test-dir build --output-on-failure found no tests"), r->text);
  CHECK_FALSE(base::contains(r->text, "): ok"));
}

namespace {

bool here(const char* program) { return base::find_in_path(program) != program; }

// What a project's own build command does to the blocks beside its code.
struct ByCommand {
  test::TempDir d{"bycmd"};
  project::Config cfg;
  ByCommand() { beside_project(d); }
  build::TestRun run(const std::vector<std::string>& blocks) {
    build::TestService svc(d.path(), cfg);
    auto r = blocks.empty() ? svc.check_project() : svc.build_and_test(blocks, true);
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    return *r;
  }
  void write(const std::string& block, const std::string& text) const { test::write(d / ("blocks/" + block + "/impl/" + block + ".cpp"), text); }
  // quests is in the program, house is not; then house is too and does not compile.
  void check(const std::string& who_compiles) {
    const auto quests = run({"quests"});
    CHECK_MESSAGE(quests.text == "build ok\n", quests.text);
    const auto house = run({"house"});
    CHECK_MESSAGE(house.build_ok, house.text);
    CHECK_MESSAGE(base::contains(house.text, "NOT IN THE PROGRAM: " + who_compiles + " compiles house."), house.text);
  }
  void check_left_out(const std::string& block) {
    const auto r = run({block});
    CHECK_MESSAGE(base::contains(r.text, "NOT IN THE PROGRAM"), r.text);
  }
  void check_broken() {
#ifdef _WIN32
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));  // make knows the time of a file to the second there
#endif
    write("house", "#include \"house.hpp\"\nnamespace house {\nint enter() { return missing_name; }\n}\n");
    const auto quests = run({"quests"});
    CHECK_FALSE(quests.build_ok);
    CHECK_MESSAGE((quests.broken == Blocks{"house"}), quests.text);
    CHECK_MESSAGE(base::contains(quests.text, "quests compiles; what fails is in house"), quests.text);
  }
};

const std::string kFlags = "-Iblocks/quests/api -Iblocks/house/api";

}  // namespace

TEST_CASE("testing: the project's own command with CMake says which blocks it compiles (bugs.txt 44)") {
  if (!here("cmake") || !here("ninja")) return;
  ByCommand p;
  SUBCASE("a tree the command makes") { p.cfg.build_command = "cmake -S . -B out/debug -G Ninja && cmake --build out/debug"; }
  SUBCASE("a tree without compile_commands.json") {
    p.cfg.build_command = "cmake -S . -B out/debug -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=OFF && cmake --build out/debug";
  }
  SUBCASE("a tree of make") {
    if (!here("make")) return;
    p.cfg.build_command = "cmake -S . -B out/debug -G \"Unix Makefiles\" -DCMAKE_EXPORT_COMPILE_COMMANDS=OFF && cmake --build out/debug";
  }
  if (p.cfg.build_command.empty()) return;
  game_of(p.d, "blocks/quests/impl/quests.cpp");
  p.check("no target of the project's CMakeLists.txt");
  game_of(p.d, "blocks/quests/impl/quests.cpp blocks/house/impl/house.cpp");
  CHECK_MESSAGE(p.run({"house"}).text == "build ok\n", p.cfg.build_command);
  if (base::contains(p.cfg.build_command, "Makefiles")) return;  // how it compiles a file is not asked
  p.check_broken();
}

TEST_CASE("testing: make is asked which blocks it compiles, and nothing is done for it (bugs.txt 44)") {
  if (!here("make")) return;
  ByCommand p;
  p.cfg.build_command = "make -j2";
  const auto makefile = [&](const std::string& sources, const std::string& more = "") {
    test::write(p.d / "Makefile", "SRC := src/main.cpp " + sources + "\nOBJ := $(SRC:.cpp=.o)\ngame: $(OBJ)\n\t@$(CXX) $^ -o $@\n%.o: %.cpp\n\t@$(CXX) " + kFlags +
                                      " -c $< -o $@\n" + more);
  };
  SUBCASE("a makefile") {
    makefile("blocks/quests/impl/quests.cpp");
    p.check("nothing in the project's build (make -j2)");
    makefile("blocks/quests/impl/quests.cpp blocks/house/impl/house.cpp");
    CHECK(p.run({"house"}).text == "build ok\n");
    p.check_broken();
  }
  SUBCASE("a project without CMake: it is not given one") {
    std::filesystem::remove(p.d / "CMakeLists.txt");
    makefile("blocks/quests/impl/quests.cpp");
    p.check("nothing in the project's build (make -j2)");
    CHECK_FALSE(std::filesystem::exists(p.d / "CMakeLists.txt"));
    CHECK((std::filesystem::exists(p.d / "game") || std::filesystem::exists(p.d / "game.exe")));
    const auto tested = build::TestService(p.d.path(), p.cfg).build_and_test({"house"});  // without a test command as well
    REQUIRE(tested);
    CHECK_MESSAGE(base::contains(tested->text, "no tests"), tested->text);
    CHECK_MESSAGE(base::contains(tested->text, "NOT IN THE PROGRAM"), tested->text);
  }
  SUBCASE("one that calls make again: what the other makes compile is known by its objects") {
    test::write(p.d / "blocks/quests/impl/Makefile", "quests.o: quests.cpp\n\t@$(CXX) -I../api -c $< -o $@\n");
    makefile("", "game: | quests\nquests:\n\t$(MAKE) -C blocks/quests/impl\n.PHONY: quests\n");
    p.check("nothing in the project's build (make -j2)");
  }
  SUBCASE("one that would do more than answer is not asked") {
    makefile("blocks/quests/impl/quests.cpp", "all:\n\techo x >> built.txt && $(MAKE) game\n");
    p.cfg.build_command = "make all";
    p.check("nothing in the project's build (make all)");  // by the objects
    CHECK(test::read(p.d / "built.txt") == "x\nx\n");      // one for each build
  }
}

TEST_CASE("testing: a compiler or a script as the build command names its files, and what nobody can know is said (bugs.txt 44)") {
#ifndef _WIN32
  if (!here("g++")) return;
  ByCommand p;
  SUBCASE("a compiler") {
    p.cfg.build_command = "mkdir -p bin && g++ " + kFlags + " src/main.cpp blocks/quests/impl/*.cpp -o bin/game";
    p.check("nothing in the project's build (" + p.cfg.build_command + ")");
    p.cfg.build_command = "mkdir -p bin && g++ " + kFlags + " src/main.cpp blocks/quests/impl/*.cpp blocks/house/impl/house.cpp -o bin/game -lm > log.txt";
    CHECK(p.run({"house"}).text == "build ok\n");
    p.cfg.build_command = "g++ " + kFlags + " $(pkg-config --cflags --silence-errors no-such-library) src/main.cpp -o game";
    p.check_left_out("quests");
    p.cfg.build_command = "g++ " + kFlags + " src/main.cpp $(ls blocks/*/impl/*.cpp) -o game";
    CHECK(base::contains(p.run({"house"}).text, "NOT KNOWN whether the program has house"));
    p.cfg.build_command = "g++ " + kFlags + " src/main.cpp blocks/quests/impl/quests.cpp blocks/house/impl/house.cpp -o game";
    CHECK(p.run({"house"}).text == "build ok\n");
    p.write("house", "#include \"house.hpp\"\nnamespace house {\nint enter() { return missing_name; }\n}\n");
    CHECK((p.run({"house"}).broken == Blocks{"house"}));
    const auto quests = p.run({"quests"});
    CHECK((quests.broken == Blocks{"house"}));
  }
  SUBCASE("a script") {
    test::write(p.d / "build.sh", "#!/bin/sh\nset -e\n# the game\ng++ " + kFlags + " \\\n  src/main.cpp blocks/quests/impl/quests.cpp \\\n  -o game\n");
    p.cfg.build_command = "sh build.sh";
    p.check("nothing in the project's build (sh build.sh)");
  }
  SUBCASE("a script that says nothing of it") {
    test::write(p.d / "build.sh", "for f in src/main.cpp blocks/quests/impl/quests.cpp; do g++ " + kFlags + " -c $f -o /dev/null; done\n");
    p.cfg.build_command = "sh build.sh";
    const auto r = p.run({"house"});
    CHECK(r.build_ok);
    CHECK_FALSE(base::contains(r.text, "NOT IN THE PROGRAM"));
    CHECK_MESSAGE(base::contains(r.text, "NOT KNOWN whether the program has house: the build (sh build.sh) does not show"), r.text);
    // A list of commands somebody else writes says it of the files it names.
    test::write(p.d / "compile_commands.json", "[{\"directory\": \"" + p.d.path().string() + "\", \"file\": \"blocks/house/impl/house.cpp\", \"command\": \"g++ " + kFlags +
                                                   " -c blocks/house/impl/house.cpp\"}]");
    CHECK(p.run({"house"}).text == "build ok\n");
  }
#endif
}

TEST_CASE("testing: a build tree from before the last change of CMakeLists.txt is not believed (bugs.txt 44)") {
  if (!here("cmake") || !here("ninja")) return;
  ByCommand p;
  game_of(p.d, "blocks/quests/impl/quests.cpp");
  p.cfg.build_command = "cmake -S . -B build/new -G Ninja && cmake --build build/new";
  CHECK(base::contains(p.run({"house"}).text, "NOT IN THE PROGRAM"));
  std::filesystem::rename(p.d / "build/new", p.d / "build/old");  // a tree nobody builds any more
  test::write(p.d / "blocks/house/impl/house.cpp", test::read(p.d / "blocks/house/impl/house.cpp") + "\n");
  game_of(p.d, "blocks/quests/impl/quests.cpp blocks/house/impl/house.cpp");
  CHECK(p.run({"house"}).text == "build ok\n");
}
