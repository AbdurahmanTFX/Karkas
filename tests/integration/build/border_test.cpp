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
  write(s.root / "tests/border/sum/t.sh", "test \"$(sh add.sh 2 3)\" = 6\n");
  d = s.done();
  CHECK_MESSAGE((kinds(d) == List{"border sum"}), build::to_text(d));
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
