#include <doctest/doctest.h>

#include <fmt/format.h>

#include "kk/base/platform.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"
#include "kk/build/run.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"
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
#endif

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
