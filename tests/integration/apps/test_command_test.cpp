// karkas test as a person and the window give it: the program itself runs the tests of a project with a test command of its own.
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <string>

#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using base::contains;

#ifndef _WIN32
namespace {

struct Project {
  explicit Project(const std::string& command) {
    test::write(d / "project.ksl", "@project sample\nlang shell\nidea a script\n");
    test::write(d / "blocks/part/block.ksl", "@block part\npurpose is a part\nkind leaf\nthread any\n");
    test::write(d / "blocks/part/part.sh", "echo part\n");
    test::write(d / "karkas.toml", "[test]\ncommand = \"" + command + "\"\n[limits]\nsilence_s = 2\n");
  }
  [[nodiscard]] base::RunResult karkas_test() const {
    base::RunOptions o;
    o.argv = {KK_KARKAS, "test"};
    o.cwd = d.path();
    o.timeout = std::chrono::seconds(60);
    const auto r = base::run(o);
    REQUIRE(r);
    return *r;
  }
  test::TempDir d{"test_command"};
};

}  // namespace

TEST_CASE("karkas test: its exit code says whether the tests passed") {
  CHECK(Project("true").karkas_test().exit_code == 0);
  const auto bad = Project("echo one is two; false").karkas_test();
  CHECK_MESSAGE(bad.exit_code == 1, bad.output);
  CHECK_MESSAGE(contains(bad.output, "one is two"), bad.output);
}

TEST_CASE("karkas test: tests that hang are ended and called not finished, neither passed nor failed (ADR 0100)") {
  const auto r = Project("echo waits for a wall; sleep 50").karkas_test();
  CHECK(r.exit_code == 1);
  CHECK_MESSAGE(contains(r.output, "NOT FINISHED: it wrote nothing for 2 s"), r.output);
  CHECK_MESSAGE(contains(r.output, "waits for a wall"), r.output);
}

TEST_CASE("karkas test: a stop from the window ends the tests too, not only the command (ADR 0100)") {
  // The window interrupts the command alone, not what it started.
  const Project p("echo $$ > tests.pid; echo begun; kill -INT $PPID; sleep 50; touch went_on");
  const auto r = p.karkas_test();
  CHECK_MESSAGE(r.exit_code == 1, r.exit_code);
  CHECK_MESSAGE(contains(r.output, "NOT FINISHED: it was stopped"), r.output);
  CHECK_FALSE(base::pid_alive(std::stoi(test::read(p.d / "tests.pid"))));
  CHECK_FALSE(std::filesystem::exists(p.d / "went_on"));
}

TEST_CASE("karkas test: a block that no target compiles is written into the CMakeLists.txt, when the program builds with it (ADR 0121)") {
  if (base::find_in_path("cmake") == "cmake" || base::find_in_path("ninja") == "ninja") return;
  test::TempDir d{"entered"};
  const std::string cmake = "cmake_minimum_required(VERSION 3.20)\nproject(own CXX)\nadd_executable(game src/main.cpp)\n";
  test::write(d / "project.ksl", "@project own\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose runs\nkind entry\nthread main\nfiles src/main.cpp\n");
  test::write(d / "src/main.cpp", "int enter() { return 0; }\nint main() { return enter(); }\n");
  test::write(d / "blocks/house/block.ksl", "@block house\npurpose has rooms\nkind leaf\nthread any\nfn enter() -> int\n");
  test::write(d / "blocks/house/api/house.hpp", "#pragma once\nint enter();\n");
  test::write(d / "blocks/house/impl/house.cpp", "#include \"house.hpp\"\nint enter() { return 0; }\n");
  test::write(d / "CMakeLists.txt", cmake);
  const auto run = [&](std::vector<std::string> args) {
    base::RunOptions o;
    o.argv = {KK_KARKAS, "test"};
    o.argv.insert(o.argv.end(), args.begin(), args.end());
    o.cwd = d.path();
    o.timeout = std::chrono::seconds(120);
    const auto r = base::run(o);
    REQUIRE(r);
    return r->output;
  };
  // The old place still has the function: two of them do not link.
  const auto twice = run({"house"});
  CHECK_MESSAGE(contains(twice, "NOT IN THE PROGRAM"), twice);
  CHECK_MESSAGE(contains(twice, "the program does not build so; CMakeLists.txt is as it was"), twice);
  CHECK_MESSAGE(contains(twice, "multiple definition"), twice);
  CHECK(test::read(d / "CMakeLists.txt") == cmake);
  CHECK(std::filesystem::exists(d / "build/game"));  // the program that was there is there again
  test::write(d / "src/main.cpp", "int main() { return 0; }\n");
  const auto whole = run({});  // the check of the project only says it
  CHECK_MESSAGE(contains(whole, "NOT IN THE PROGRAM"), whole);
  CHECK_FALSE(contains(test::read(d / "CMakeLists.txt"), "house.cpp"));
  const auto once = run({"house"});
  CHECK_MESSAGE(contains(once, "Karkas wrote into the project's build: CMakeLists.txt: blocks/house/impl/house.cpp"), once);
  CHECK_FALSE_MESSAGE(contains(once, "NOT IN THE PROGRAM"), once);
  CHECK(contains(test::read(d / "CMakeLists.txt"), "target_sources(game PRIVATE\n    blocks/house/impl/house.cpp\n)"));
  // Whoever calls it was changed first: without the block nothing builds.
  test::write(d / "CMakeLists.txt", cmake);
  test::write(d / "src/main.cpp", "#include \"house.hpp\"\nint main() { return enter(); }\n");
  const auto called = run({"house"});
  CHECK_MESSAGE(contains(called, "Karkas wrote into the project's build: CMakeLists.txt: blocks/house/impl/house.cpp, blocks/house/api (headers)"), called);
  CHECK_MESSAGE(contains(called, "build ok"), called);
  // A fault somewhere else is no reason to take it out again.
  test::write(d / "CMakeLists.txt", cmake);
  test::write(d / "src/main.cpp", "#include \"house.hpp\"\nint main() { return enter() + missing; }\n");
  const auto other = run({"house"});
  CHECK_MESSAGE(contains(other, "Karkas wrote into the project's build"), other);
  CHECK_MESSAGE(contains(other, "house compiles; what fails is in app"), other);
  CHECK(contains(test::read(d / "CMakeLists.txt"), "house.cpp"));
  // Nor are the errors that were hidden while it was left out.
  test::write(d / "CMakeLists.txt", cmake);
  test::write(d / "src/main.cpp", "#include \"house.hpp\"\nint main() { return enter(); }\n");
  test::write(d / "blocks/house/impl/house.cpp", "#include \"house.hpp\"\nint nowhere();\nint enter() { return nowhere(); }\n");
  const auto hidden = run({"house"});
  CHECK_MESSAGE(contains(hidden, "Karkas wrote into the project's build"), hidden);
  CHECK_MESSAGE(contains(hidden, "undefined reference to `nowhere()'"), hidden);
  CHECK(contains(test::read(d / "CMakeLists.txt"), "house.cpp"));
  test::write(d / "blocks/house/impl/house.cpp", "#include \"house.hpp\"\nint enter() { return 0; }\n");
  // Of two programs nobody can say which.
  test::write(d / "CMakeLists.txt", cmake + "add_executable(editor src/main.cpp)\n");
  test::write(d / "src/main.cpp", "int main() { return 0; }\n");
  const auto two = run({"house"});
  CHECK_MESSAGE(contains(two, "Karkas cannot tell which target it belongs to"), two);
  CHECK_FALSE(contains(test::read(d / "CMakeLists.txt"), "house.cpp"));
}
#endif
