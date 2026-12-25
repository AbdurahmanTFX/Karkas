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
#endif
