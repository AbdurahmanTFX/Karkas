// karkas edit as a person types it.
#include <doctest/doctest.h>

#include <string>

#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/test/support.hpp"

using namespace kk;

#ifndef _WIN32
TEST_CASE("edit: --dry-run batch shows the edits and leaves the cards alone (T-0009)") {
  test::FixtureCopy p("wavkit");
  const auto card = test::read(p / "blocks/mix/block.ksl");
  test::write(p / "edits.txt", "purpose mix \"sums the tracks into one stream\"\n");
  const auto karkas = [&](const std::string& args) {
    base::RunOptions o;
    o.argv = base::shell_argv(std::string("exec '") + KK_KARKAS + "' " + args + " 2>&1");
    o.cwd = p.path();
    const auto r = base::run(o);
    REQUIRE(r);
    CHECK_MESSAGE(r->exit_code == 0, r->output);
    return r->output;
  };
  const auto shown = karkas("edit --dry-run batch edits.txt");
  CHECK_MESSAGE(base::contains(shown, "+purpose sums the tracks into one stream"), shown);
  CHECK(test::read(p / "blocks/mix/block.ksl") == card);
  const auto done = karkas("edit batch edits.txt");
  CHECK_MESSAGE(base::contains(done, "applied 1 edits"), done);
  CHECK(base::contains(test::read(p / "blocks/mix/block.ksl"), "purpose sums the tracks into one stream"));
}
#endif
