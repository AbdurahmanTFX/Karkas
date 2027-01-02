// The gate holds a piece cut out of old code to what others know of it (docs/adr/0124).
#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/build/border.hpp"
#include "kk/build/done.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using List = std::vector<std::string>;

#ifndef _WIN32
namespace {

struct Old {
  TempDir t{"old_code"};
  Env data{"XDG_DATA_HOME", (t.path() / "data").string()};
  fs::path root = t / "shop";
  project::Config cfg;
  Old() {
    write(root / "project.ksl", "@project shop\nlang    bash\n");
    write(root / "blocks/code/block.ksl", "@block code\npurpose all\nkind    leaf\nthread  any\nfiles   ./\nbox     open\n");
    write(root / "blocks/sum/block.ksl", "@block sum\npurpose adds\nkind    leaf\nthread  any\nfiles   add.sh\nborder  wanted\n");
    write(root / "add.sh", "echo $(($1 + $2))\n");
    write(root / "main.sh", "sh add.sh 1 2\n");
    cfg.test_command = "true";
    cfg.run_command = "sh main.sh";
    cfg.done_wait_s = 1;
    REQUIRE(edit::take_snapshot(root, "faster"));
  }
  build::Done done() {
    auto d = build::check_done(root, cfg);
    REQUIRE_MESSAGE(d, d.error().message);
    return *d;
  }
};

const std::string kTested = "@block sum\npurpose adds\nkind    leaf\nthread  any\nfiles   add.sh\nborder  \"sh tests/border/sum/t.sh\"\n";

List kinds(const build::Done& d) {
  List out;
  for (const auto& m : d.missing) out.push_back(m.block.empty() ? m.kind : m.kind + " " + m.block);
  std::ranges::sort(out);
  return out;
}

}  // namespace

TEST_CASE("done: a changed piece needs a test of its border, one with another behaviour a person (ADR 0124)") {
  Old s;
  write(s.root / "add.sh", "echo $(($2 + $1))\n");
  auto d = s.done();
  CHECK_MESSAGE((kinds(d) == List{"border sum"}), build::to_text(d));
  CHECK_MESSAGE(base::contains(build::to_text(d), "tests/border/sum/"), build::to_text(d));
  write(s.root / "blocks/sum/block.ksl", "@block sum\npurpose adds\nkind    leaf\nthread  any\nfiles   add.sh\nborder  \"sh tests/border/sum/t.sh\"\n");
  write(s.root / "tests/border/sum/t.sh", "test \"$(sh add.sh 2 3)\" = 5\n");
  d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
  write(s.root / "add.sh", "echo $(($2 * $1))\n");
  d = s.done();
  CHECK_MESSAGE((kinds(d) == List{"behaviour sum"}), build::to_text(d));
  CHECK_MESSAGE(base::contains(build::to_text(d), "karkas accept sum"), build::to_text(d));
  REQUIRE(build::accept_border(s.root, "sum"));
  d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
  CHECK_MESSAGE(base::contains(build::to_text(d), "a person accepted it"), build::to_text(d));
  // The tests are changed to what was accepted.
  write(s.root / "tests/border/sum/t.sh", "test \"$(sh add.sh 2 3)\" = 6\n");
  d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
  CHECK_MESSAGE(base::contains(build::to_text(d), "tests/border/sum/ say the new one"), build::to_text(d));
  // Nobody accepted this one.
  write(s.root / "add.sh", "echo $(($2 * $1 * 1))\n");
  d = s.done();
  CHECK_MESSAGE((kinds(d) == List{"border sum"}), build::to_text(d));
}

TEST_CASE("done: the tests of a border are among those of the project too, and an accepted behaviour gets through (ADR 0124)") {
  Old s;
  s.cfg.test_command = "sh tests/border/sum/t.sh";
  write(s.root / "blocks/sum/block.ksl", kTested);
  write(s.root / "tests/border/sum/t.sh", "test \"$(sh add.sh 2 3)\" = 5\n");
  write(s.root / "add.sh", "echo $(($2 * $1))\n");
  auto d = s.done();
  CHECK_MESSAGE((kinds(d) == List{"behaviour sum", "tests"}), build::to_text(d));
  REQUIRE(build::accept_border(s.root, "sum"));
  d = s.done();
  CHECK_MESSAGE((kinds(d) == List{"tests"}), build::to_text(d));
  CHECK_MESSAGE(base::contains(build::to_text(d), "change them to the new one: tests/border/sum/"), build::to_text(d));
  write(s.root / "tests/border/sum/t.sh", "test \"$(sh add.sh 2 3)\" = 6\n");
  d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
}

TEST_CASE("done: a piece behaves in another way because of what it stands on (ADR 0124)") {
  Old s;
  write(s.root / "add.sh", ". ./more.sh\necho $(($1 + $2 + more))\n");
  write(s.root / "more.sh", "more=0\n");
  write(s.root / "blocks/sum/block.ksl", kTested);
  write(s.root / "tests/border/sum/t.sh", "test \"$(sh add.sh 2 3)\" = 5\n");
  write(s.root / "blocks/idle/block.ksl", "@block idle\npurpose waits\nkind    leaf\nthread  any\nfiles   idle.sh\nborder  \"false\"\n");
  write(s.root / "idle.sh", "sleep 0\n");
  REQUIRE(edit::take_snapshot(s.root, "next"));
  write(s.root / "main.sh", "sh add.sh 1 1\n");
  auto d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
  CHECK_MESSAGE(base::contains(build::to_text(d), "note: no answer from the tests of a border, and none before this task: idle"), build::to_text(d));
  write(s.root / "more.sh", "more=1\n");
  d = s.done();
  CHECK_MESSAGE((kinds(d) == List{"behaviour sum"}), build::to_text(d));
}

TEST_CASE("done: a piece cut out is no new code, a box nothing is left in lacks nothing (ADR 0124)") {
  Old s;
  write(s.root / "blocks/later/block.ksl", "@block later\npurpose for another day\nkind    leaf\nthread  any\n");
  REQUIRE(edit::take_snapshot(s.root, "next"));
  write(s.root / "blocks/main/block.ksl", "@block main\npurpose starts\nkind    leaf\nthread  any\nfiles   main.sh\nborder  wanted\n");
  auto d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
  CHECK_MESSAGE(base::contains(build::to_text(d), "designed, not written yet: later"), build::to_text(d));
  write(s.root / "src/first.sh", "echo 1\n");
  write(s.root / "blocks/first/block.ksl", "@block first\npurpose new\nkind    leaf\nthread  any\nfiles   src/first.sh\n");
  d = s.done();
  CHECK_MESSAGE((kinds(d) == List{"unwritten later"}), build::to_text(d));
}

TEST_CASE("done: the answer about a border says first what to do, then the end of what its test said (ADR 0124)") {
  Old s;
  write(s.root / "blocks/sum/block.ksl", kTested);
  const std::string noise = "for i in 1 2 3 4 5 6 7 8 9; do echo a long line of a test that says a lot about what it is doing now $i; done\n";
  write(s.root / "tests/border/sum/t.sh", noise + "test \"$(sh add.sh 2 3)\" = 5 || { echo expected 5 and not \"$(sh add.sh 2 3)\"; exit 1; }\n");
  write(s.root / "add.sh", "echo $(($2 * $1))\n");
  auto said = build::to_text(s.done());
  CHECK_MESSAGE(base::contains(said, "karkas accept sum"), said);
  CHECK_MESSAGE(base::contains(said, "expected 5 and not 6"), said);
  write(s.root / "tests/border/sum/t.sh", noise + "test -f nowhere.h || { echo there is no nowhere.h; exit 1; }\n");
  said = build::to_text(s.done());
  CHECK_MESSAGE(base::contains(said, "[border] sum: its test fails on the code before this task and on yours"), said);
  CHECK_MESSAGE(base::contains(said, "there is no nowhere.h"), said);
  write(s.root / "tests/border/sum/t.sh", "true\n");
  said = build::to_text(s.done());
  CHECK_MESSAGE(base::contains(said, "[border] sum: its test passes on the code before this task even when the files of sum are broken there"), said);
}

TEST_CASE("done: a change inside the uncut code is a note, a piece nobody touched is asked nothing (ADR 0124)") {
  Old s;
  write(s.root / "main.sh", "sh add.sh 1 1\n");
  auto d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
  CHECK_MESSAGE(base::contains(build::to_text(d), "changed inside the uncut code: main.sh"), build::to_text(d));
  // Its card alone is no change of its behaviour.
  write(s.root / "blocks/sum/block.ksl", "@block sum\npurpose adds two numbers\nkind    leaf\nthread  any\nfiles   add.sh\nborder  wanted\n");
  d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
  write(s.root / "add.sh", "echo $(($2 + $1))\n");
  write(s.root / "blocks/sum/block.ksl", "@block sum\npurpose adds\nkind    leaf\nthread  any\nfiles   add.sh\nborder  none \"it needs the shop\"\n");
  d = s.done();
  CHECK_MESSAGE(d.ok(), build::to_text(d));
  CHECK_MESSAGE(base::contains(build::to_text(d), "the border of sum is not covered: it needs the shop"), build::to_text(d));
}
#endif
