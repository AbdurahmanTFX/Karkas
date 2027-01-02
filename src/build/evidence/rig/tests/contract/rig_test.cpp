// The tests of a project one at a time, in a copy of it (docs/adr/0095). Real builds of a few lines each.
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/build/rig.hpp"
#include "kk/project/config.hpp"
#include "kk/test/git_repo.hpp"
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

// A machine without this program says nothing of these cases.
bool missing(const char* program) {
  if (base::find_in_path(program) != program) return false;
  MESSAGE("there is no ", program, " here");
  return true;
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

// On Windows a path ends after 260 characters: one that leads to the project twice ends before the name of its file does.
TEST_CASE("rig: the way to the project stands once in the names of the files a run writes (T-0024)") {
  test::TempDir dir("rig");
  small_project(dir.path());
  // A test that fails, so that its output is seen: what another program has written by its end.
  test::write(dir / "tests/pop.cpp",
              "#include <cstdio>\n#include <cstdlib>\n#include <filesystem>\n#ifdef _WIN32\n#define PUSH \"push\"\n#else\n#define PUSH \"./push\"\n#endif\n"
              "int main() {\n  if (std::system(PUSH) != 0) return 2;\n"
              "  for (const auto& e : std::filesystem::recursive_directory_iterator(std::getenv(\"GCOV_PREFIX\")))\n"
              "    if (e.path().extension() == \".gcda\") std::printf(\"wrote %s\\n\", e.path().string().c_str());\n  return 1;\n}\n");
  auto rig = open(dir.path());
  built(*rig);
  const auto r = ran(*rig, "pop");
  std::vector<std::string> wrote;
  for (const auto& l : base::split(r.output, '\n')) {
    if (contains(l, "wrote ") && contains(l, ".gcda")) wrote.push_back(l);
  }
  REQUIRE_MESSAGE(wrote.size() == 2, r.output);  // of push.cpp and ring.cpp
  const auto name = dir.path().filename().string();
  for (const auto& w : wrote) CHECK_MESSAGE(w.find(name) == w.rfind(name), w);
}

// The compiler writes the folder's own name, or the one it was opened by: they may be as far from the root as they like (T-0024).
TEST_CASE("rig: the lines are found too where the project is opened by a link to its folder") {
  for (const auto& [own, link] : {std::pair("a/b/c/toy", "link"), std::pair("toy", "a/b/c/link")}) {
    CAPTURE(link);
    test::TempDir dir("rig");
    small_project(dir / own);
    std::error_code ec;
    fs::create_directories((dir / link).parent_path(), ec);
    fs::create_directory_symlink(dir / own, dir / link, ec);
    if (ec) return;  // Windows asks for a right
    auto rig = open(dir / link);
    built(*rig);
    CHECK(lines_of(ran(*rig, "push", true), "src/ring.cpp", 4) == "1 2 3");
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

TEST_CASE("rig: a folder with folders in it gives its place to a file") {
  test::TempDir dir("rig");
  small_project(dir.path());
  test::write(dir / "notes/old/a.txt", "a\n");
  auto rig = open(dir.path());
  CHECK(fs::exists(rig->tree() / "notes/old/a.txt"));
  fs::remove_all(dir / "notes");
  test::write(dir / "notes", "one file now\n");
  const auto again = rig->sync();
  REQUIRE_MESSAGE(again, (again ? "" : again.error().str()));
  CHECK(test::read(rig->tree() / "notes") == "one file now\n");
}

#ifndef _WIN32
TEST_CASE("rig: files that a link of the project leads to are neither copied nor removed") {
  if (missing("git")) return;
  for (const bool copied : {false, true}) {  // the copy is there already when the folder moves
    CAPTURE(copied);
    test::TempDir dir("rig"), elsewhere("elsewhere");
    small_project(dir.path());
    test::write(dir / "data/a.txt", "a\n");
    const auto git = [&](std::vector<std::string> args) {
      base::RunOptions o;
      o.argv = {"git", "-c", "user.name=o", "-c", "user.email=o@t", "-c", "commit.gpgsign=false"};
      o.argv.insert(o.argv.end(), args.begin(), args.end());
      o.cwd = dir.path();
      const auto r = base::run(o);
      REQUIRE(r);
      REQUIRE_MESSAGE(r->ok(), r->output);
    };
    git({"init", "-q"});
    git({"add", "-A"});
    git({"commit", "-q", "-m", "first"});
    auto rig = copied ? open(dir.path()) : nullptr;
    // The folder moves out of the project and a link takes its place: git still lists its files, until the link is added.
    fs::create_directories(elsewhere / "data");
    fs::rename(dir / "data/a.txt", elsewhere / "data/a.txt");
    fs::remove(dir / "data");
    fs::create_directory_symlink(elsewhere / "data", dir / "data");
    if (!rig) rig = open(dir.path());
    for (const bool added : {false, true}) {
      CAPTURE(added);
      if (added) git({"add", "-A"});
      const auto again = rig->sync();
      REQUIRE_MESSAGE(again, (again ? "" : again.error().str()));
      CHECK(fs::is_symlink(rig->tree() / "data"));
      CHECK(fs::exists(elsewhere / "data/a.txt"));
    }
  }
}
#endif

TEST_CASE("rig: what git ignores is not copied") {
  test::TempDir dir("rig");
  small_project(dir.path());
  test::write(dir / ".karkas/cache/old.bin", "x");
  test::write(dir / "build/ring.o", "x");
  auto rig = open(dir.path());
  CHECK(fs::exists(rig->tree() / "src/ring.cpp"));
  CHECK_FALSE(fs::exists(rig->tree() / "build"));  // the build folder of the project, also without git
  CHECK_FALSE(fs::exists(rig->tree() / ".karkas"));
  test::write(dir / "a.txt", "the first name of all\n");
  test::git(dir.path(), {"init", "-q"});
  test::make_talkative(dir.path());
  rig.reset();  // it holds the copy
  CHECK(fs::exists(open(dir.path())->tree() / "a.txt"));  // what git says to its user is no name (T-0045)
}

TEST_CASE("rig: a project of another kind says how its tests are listed and run") {
  test::TempDir dir("rig");
  test::write(dir / "tests.txt", "adds\nfails\n\n");
  test::write(dir / "app.rb", "one\ntwo\nthree\n");
  test::write(dir / "run.sh", "printf 'SF:app.rb\\nDA:1,1\\nDA:2,0\\nDA:3,4\\nend_of_record\\n' > \"$2\"\ntest \"$1\" = adds\n");
  project::Config cfg;
  CHECK_FALSE(build::make_rig(dir.path(), cfg));  // nothing says how
  const auto e = build::make_rig(dir.path(), cfg);
  CHECK(contains(e.error().message, "list_command"));
  cfg.evidence.list_command = "cat tests.txt";
  cfg.evidence.coverage_command = "sh run.sh {test} {out}";
  auto rig = open(dir.path(), cfg);
  CHECK_FALSE(rig->compiles());
  built(*rig);  // there is nothing to build
  CHECK(*rig->tests() == std::vector<std::string>{"adds", "fails"});
  const auto adds = ran(*rig, "adds", true);
  CHECK(adds.passed);
  CHECK(lines_of(adds, "app.rb") == "1 3");
  CHECK_FALSE(ran(*rig, "fails", true).passed);
}

#ifdef __linux__
TEST_CASE("rig: a change that crashes leaves no core with the system") {
  test::TempDir dir("rig");
  test::write(dir / "app.rb", "one\n");
  project::Config cfg;
  cfg.evidence.list_command = "awk '/^Max core/ {print \"at most \" $5}' /proc/self/limits";
  cfg.evidence.coverage_command = "true";
  auto rig = open(dir.path(), cfg);
  CHECK(*rig->tests() == std::vector<std::string>{"at most 1"});
}
#endif

TEST_CASE("rig: a test that is known runs after a change of the code without the list, which the change may have broken") {
  test::TempDir dir("rig"), out("listed");
  const auto count = out / "count.txt";
  auto lists = [&] { return base::split(fs::exists(count) ? test::read(count) : std::string(), '\n').size(); };
  test::write(dir / "app.rb", "one\n");
  test::write(dir / "list.sh", "echo x >> '" + count.generic_string() + "'\ngrep -q broken app.rb && exit 1\necho adds\necho fails\n");
  project::Config cfg;
  cfg.evidence.list_command = "sh list.sh";
  cfg.evidence.coverage_command = "test {test} = adds";
  auto rig = open(dir.path(), cfg);
  built(*rig);
  CHECK(rig->tests()->size() == 2);
  CHECK(lists() == 1);
  test::write(rig->tree() / "app.rb", "broken\n");
  built(*rig, {"adds"});
  CHECK(ran(*rig, "adds").passed);
  CHECK_FALSE(ran(*rig, "fails").passed);
  CHECK(lists() == 1);
  // Who asks which tests there are gets those of the code as it is.
  CHECK_FALSE(rig->tests());
  CHECK(lists() == 2);
  CHECK(ran(*rig, "adds").passed);
  // Of a project that came over again nothing is known.
  REQUIRE(rig->sync());
  test::write(rig->tree() / "list.sh", "echo others\n");
  CHECK_FALSE(rig->run("adds"));
  CHECK(ran(*rig, "others").passed == false);
}

TEST_CASE("rig: a file of Python that changed is read again, however fast it changed") {
  if (missing("python3")) return;
  test::TempDir dir("rig");
  test::write(dir / "shop/tax.py", "RATE = 1\n");
  test::write(dir / "test_tax.py", "from shop import tax\nassert tax.RATE == 1\n");
  project::Config cfg;
  cfg.evidence.list_command = "python3 -c \"from shop import tax; print('one')\"";
  cfg.evidence.coverage_command = "python3 test_tax.py";
  auto rig = open(dir.path(), cfg);
  CHECK(ran(*rig, "one").passed);
  // Python knows a compiled file by the time and the size of its source.
  const auto file = rig->tree() / "shop/tax.py";
  const auto time = fs::last_write_time(file);
  for (const char* rate : {"2", "1", "3"}) {
    CAPTURE(rate);
    test::write(file, std::string("RATE = ") + rate + "\n");
    fs::last_write_time(file, time);
    built(*rig);
    CHECK(ran(*rig, "one").passed == (rate[0] == '1'));
  }
}

TEST_CASE("rig: the tests of a Python project need no settings") {
  if (missing("python3")) return;
  test::TempDir dir("rig");
  test::write(dir / "project.ksl", "@project shop\nlang python\n");
  test::write(dir / "shop/tax.py", "RATE = 20\n\n\ndef total(n):\n    return n * RATE\n\n\ndef idle():\n    return 7\n");
  test::write(dir / "tests/test_tax.py",
              "import unittest\nfrom shop import tax\n\n\nclass TaxTest(unittest.TestCase):\n    def test_total(self):\n        self.assertEqual(tax.total(2), 40)\n\n    def test_wrong(self):\n"
              "        self.assertEqual(tax.total(2), 41)\n");
  auto rig = open(dir.path());
  built(*rig);
  const auto tests = rig->tests();
  REQUIRE_MESSAGE(tests, (tests ? "" : tests.error().str()));
  CHECK(*tests == std::vector<std::string>{"tests/test_tax.py::TaxTest::test_total", "tests/test_tax.py::TaxTest::test_wrong"});
  CHECK(rig->files_of((*tests)[0]) == std::vector<std::string>{"tests/test_tax.py"});
  const auto total = ran(*rig, (*tests)[0], true);
  CHECK_MESSAGE(total.passed, total.output);
  CHECK(lines_of(total, "shop/tax.py") == "1 4 5");  // the line of idle() ran, idle() did not
  const auto wrong = ran(*rig, (*tests)[1], true);
  CHECK_FALSE(wrong.passed);
  CHECK(contains(build::why_failed(wrong, rig->tree()), "41"));
  CHECK_FALSE(fs::exists(dir / "shop/__pycache__"));
}

TEST_CASE("rig: the tests of a JavaScript project need no settings") {
  if (missing("node")) return;
  test::TempDir dir("rig");
  test::write(dir / "package.json", "{\"name\": \"shop\", \"type\": \"module\", \"scripts\": {\"test\": \"node --test test/*.test.js\"}}\n");
  test::write(dir / "src/tax.js", "export const RATE = 20;\nexport function total(n) {\n  return n * RATE;\n}\nexport function idle() {\n  return 7;\n}\n");
  test::write(dir / "test/tax.test.js", "import { describe, it } from 'node:test';\nimport assert from 'node:assert/strict';\nimport { total } from '../src/tax.js';\n\ndescribe('tax', () => {\n"
                                        "  it('is added', () => assert.equal(total(2), 40));\n  it('is wrong', () => assert.equal(total(2), 41));\n});\n");
  project::Config cfg;
  cfg.test_command = "npm test";
  auto rig = open(dir.path(), cfg);
  built(*rig);
  const auto tests = rig->tests();
  REQUIRE_MESSAGE(tests, (tests ? "" : tests.error().str()));
  CHECK(*tests == std::vector<std::string>{"test/tax.test.js > tax > is added", "test/tax.test.js > tax > is wrong"});
  CHECK(rig->files_of((*tests)[0]) == std::vector<std::string>{"test/tax.test.js"});
  const auto added = ran(*rig, (*tests)[0], true);
  CHECK_MESSAGE(added.passed, added.output);
  CHECK(contains(" " + lines_of(added, "src/tax.js") + " ", " 3 "));
  CHECK_FALSE(contains(" " + lines_of(added, "src/tax.js") + " ", " 5 "));
  CHECK_FALSE(ran(*rig, (*tests)[1]).passed);
}

TEST_CASE("rig: what node is given beside the tests of a JavaScript project reaches them") {
  if (missing("node")) return;
  test::TempDir dir("rig");
  test::write(dir / "package.json", "{\"name\": \"shop\", \"type\": \"module\"}\n");
  test::write(dir / "test/setup.js", "globalThis.rate = 20;\n");
  test::write(dir / "test/tax.test.js", "import { it } from 'node:test';\nimport assert from 'node:assert/strict';\nassert.ok(rate, 'no setup');\nit('is added', () => assert.equal(2 * rate, 40));\n");
  project::Config cfg;
  cfg.test_command = "node --import ./test/setup.js --test test/tax.test.js";
  auto rig = open(dir.path(), cfg);
  built(*rig);
  const auto tests = rig->tests();
  REQUIRE_MESSAGE(tests, (tests ? "" : tests.error().str()));
  CHECK(*tests == std::vector<std::string>{"test/tax.test.js > is added"});
  const auto added = ran(*rig, tests->front());
  CHECK_MESSAGE(added.passed, added.output);
}

TEST_CASE("rig: the command that tests a project says what runs its tests one at a time") {
  // Instead of the program: the words it is given.
  test::TempDir dir("rig");
  test::write(dir / "tools/run", "shift\nshift\necho \"$*\"\n");
  auto asked = [&](const std::string& command) {
    project::Config cfg;
    cfg.test_command = command;
    auto rig = open(dir.path(), cfg);
    const auto t = rig->tests();
    REQUIRE_MESSAGE(t, (t ? "" : t.error().str()));
    return base::join(*t, "\n");
  };
  CHECK(asked("sh tools/run pytest -k 'not slow' tests/unit") == "list -k not slow tests/unit");
  CHECK(asked("sh tools/run python3 -m pytest -q") == "list -q");
#ifndef _WIN32  // cmd.exe sets no variable so
  CHECK(asked("LEVEL=2 sh tools/run python -m unittest discover -s tests") == "list");  // every test there is
#endif
  for (const char* other : {"cargo test", "tox", "pytest && ./lint", "node build.js", "npx jest"}) {
    CAPTURE(other);
    project::Config cfg;
    cfg.test_command = other;
    const auto r = build::make_rig(dir.path(), cfg);
    REQUIRE_FALSE(r);
    CHECK(contains(r.error().message, "list_command"));
  }
#ifndef _WIN32  // a script without an extension
  test::write(dir / ".venv/bin/python", "#!/bin/sh\nshift\necho \"own $*\"\n");
  fs::permissions(dir / ".venv/bin/python", fs::perms::owner_all);
  test::write(dir / ".gitignore", ".venv\n");  // the copy has none
  CHECK(asked("pytest tests") == "own list tests");
  CHECK(asked(".venv/bin/pytest tests") == "own list tests");
  CHECK(asked(".venv/bin/python -m pytest tests") == "own list tests");
#endif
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
  auto tree = fs::path("/tmp/copy/tree");
  tree.make_preferred();  // Windows writes the folder of the copy with \, compilers name their files with / there too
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
  // pytest: the code of the test, however long it is, then the reason.
  r = {};
  r.output = "=================================== FAILURES ===================================\n";
  for (int i = 0; i < 20; ++i) r.output += "    line_" + std::to_string(i) + "()\n";
  r.output += ">       return below.value() + 1\nE       TypeError: can only concatenate str\n\nabove.py:2: TypeError\n";
  CHECK(build::why_failed(r, tree) == "line_19()\n>       return below.value() + 1\nE       TypeError: can only concatenate str\n\nabove.py:2: TypeError");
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
