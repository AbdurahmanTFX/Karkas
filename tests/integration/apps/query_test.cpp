// karkas query as a person gives it: what it cannot read is said, and the program goes on to its own end.
#include <doctest/doctest.h>

#include <chrono>
#include <string>
#include <vector>

#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("karkas query history: a number of entries that is none is said, and nothing breaks off (T-0038)") {
  test::TempDir d{"query_history"};
  test::write(d / "project.ksl", "@project sample\nlang shell\nidea a script\n");
  test::write(d / "blocks/part/block.ksl", "@block part\npurpose is a part\nkind leaf\nthread any\nhist T-0001 first\nhist T-0002 second\n");
  const auto history = [&](const std::string& number) {
    base::RunOptions o;
    o.argv = {KK_KARKAS, "query", "history", "part"};
    if (!number.empty()) o.argv.push_back(number);
    o.cwd = d.path();
    o.timeout = std::chrono::seconds(60);
    const auto r = base::run(o);
    REQUIRE(r);
    auto said = *r;
    said.output = base::replace_all(said.output, "\r\n", "\n");  // Windows
    return said;
  };
  for (const std::string wrong : {"abc", "2x", "99999999999999999999", "1.5"}) {
    const auto r = history(wrong);
    CHECK_MESSAGE(r.exit_code == 1, r.output);
    CHECK_MESSAGE(r.output == "karkas: query history: '" + wrong + "' is no number of entries\n", r.output);
  }
  CHECK_MESSAGE(base::contains(history("").output, "first"), history("").output);
  const auto one = history("1");
  CHECK_MESSAGE(one.exit_code == 0, one.output);
  CHECK_MESSAGE(base::contains(one.output, "second"), one.output);
  CHECK_FALSE(base::contains(one.output, "first"));
}
