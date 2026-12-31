// The tests of a border run against the code as it was and as it is (docs/adr/0124).
#include <doctest/doctest.h>

#include <chrono>
#include <string>

#include "kk/base/text.hpp"
#include "kk/build/border.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using build::AtBorder;

#ifndef _WIN32
namespace {

struct Piece {
  TempDir t{"border"};
  Env data{"XDG_DATA_HOME", (t.path() / "data").string()};
  fs::path root = t / "old";
  std::string since;
  Piece() {
    write(root / "project.ksl", "@project old\nlang    bash\n");
    write(root / "add.sh", "echo $(($1 + $2))\n");
    card("border  \"sh tests/border/sum/test.sh\"");
    write(root / "tests/border/sum/test.sh", "test \"$(sh add.sh 2 3)\" = 5 || { echo 2 and 3 give \"$(sh add.sh 2 3)\"; exit 1; }\n");
    since = edit::take_snapshot(root, "before").value().id;
  }
  void card(const std::string& border) const { write(root / "blocks/sum/block.ksl", "@block sum\npurpose adds\nkind    leaf\nthread  any\nfiles   add.sh\n" + border + "\n"); }
  [[nodiscard]] build::BorderState look(std::chrono::milliseconds patience = build::kBorderTime) const {
    const auto r = build::check_borders(root, since, {"sum", "nobody"}, patience);
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    REQUIRE(r->size() == 1);
    return r->front();
  }
};

}  // namespace

TEST_CASE("border: the same behaviour, another one, a test that is wrong about the old code") {
  const Piece p;
  write(p.root / "add.sh", "echo $(($2 + $1))\n");
  CHECK(p.look().is == AtBorder::Same);
  write(p.root / "add.sh", "echo $(($2 + $1 + 1))\n");
  auto s = p.look();
  CHECK(s.is == AtBorder::Changed);
  CHECK(s.output == "2 and 3 give 6");
  CHECK_FALSE(s.accepted);
  write(p.root / "tests/border/sum/test.sh", "test \"$(sh add.sh 2 3)\" = 6 || { echo it is \"$(sh add.sh 2 3)\"; exit 1; }\n");
  s = p.look();
  CHECK(s.is == AtBorder::BadTest);  // it passes on the present code, and would tell a repair from nothing
  CHECK(s.output == "it is 5");
}

TEST_CASE("border: a card that wants a test, and one that says why there is none") {
  const Piece p;
  p.card("border  wanted");
  CHECK(p.look().is == AtBorder::NoTest);
  p.card("border  none \"it opens a window\"");
  const auto s = p.look();
  CHECK(s.is == AtBorder::NotCovered);
  CHECK(s.output == "it opens a window");
  p.card("border  \"true\"");
  const auto none = build::check_borders(p.root, "", {"sum"});
  REQUIRE(none);
  CHECK(none->front().is == AtBorder::NotCovered);
}

TEST_CASE("border: a command that hangs is ended, {out} is a folder of its own, the project stays as it is") {
  const Piece p;
  p.card("border  \"sleep 60\"");
  const auto s = p.look(std::chrono::milliseconds(300));
  CHECK(s.is == AtBorder::BadTest);
  CHECK(s.output.starts_with("it was not done after"));
  p.card("border  \"test -d {out} && cp add.sh {out}/x && sh {out}/x 1 1\"");
  const auto before = *edit::fingerprint(p.root);
  CHECK(p.look().is == AtBorder::Same);
  CHECK(*edit::fingerprint(p.root) == before);
}

TEST_CASE("border: what is installed in the project and in no snapshot is there for the old code too") {
  const Piece p;
  write(p.root / "node_modules/plus/plus.sh", "echo +\n");
  p.card("border  \"test -f node_modules/plus/plus.sh && sh add.sh 1 1\"");
  CHECK(p.look().is == AtBorder::Same);
  p.card("border  \"test -f node_modules/plus/plus.sh\"");
  CHECK(p.look().is == AtBorder::Same);
  CHECK(read(p.root / "node_modules/plus/plus.sh") == "echo +\n");
  CHECK(build::check_borders(p.root, edit::take_snapshot(p.root, "next").value().id, {"sum"}));
  CHECK(read(p.root / "node_modules/plus/plus.sh") == "echo +\n");  // the old code went, what it led to did not
}

TEST_CASE("border: the old code is asked once, again when the test is another one") {
  const Piece p;
  const auto count = (p.t / "count").string();
  p.card("border  \"echo x >> " + count + "\"");
  CHECK(p.look().is == AtBorder::Same);
  CHECK(read(count) == "x\nx\n");
  write(p.root / "add.sh", "echo 5\n");
  CHECK(p.look().is == AtBorder::Same);
  CHECK(read(count) == "x\nx\nx\n");  // only here
  write(p.root / "tests/border/sum/more.sh", "true\n");
  CHECK(p.look().is == AtBorder::Same);
  CHECK(read(count) == "x\nx\nx\nx\nx\n");
}

TEST_CASE("border: a person accepts a behaviour for exactly this code and these tests") {
  const Piece p;
  write(p.root / "add.sh", "echo 7\n");
  CHECK_FALSE(p.look().accepted);
  REQUIRE(build::accept_border(p.root, "sum"));
  auto s = p.look();
  CHECK(s.is == AtBorder::Changed);
  CHECK(s.accepted);
  write(p.root / "add.sh", "echo 8\n");
  CHECK_FALSE(p.look().accepted);
  const auto unknown = build::accept_border(p.root, "nobody");
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().message == "there is no block nobody");
}

TEST_CASE("border: the next task has its own old code, the one before is gone") {
  Piece p;
  CHECK(p.look().is == AtBorder::Same);
  const auto first = p.since;
  write(p.root / "add.sh", "echo 9\n");
  write(p.root / "tests/border/sum/test.sh", "test \"$(sh add.sh)\" = 9\n");
  p.since = edit::take_snapshot(p.root, "next").value().id;
  CHECK(p.look().is == AtBorder::Same);
  const auto folder = p.t / "data/karkas/old";
  int kept = 0;
  for (const auto& project : fs::directory_iterator(folder)) {
    for (const auto& e : fs::directory_iterator(project)) kept += e.is_directory() ? 1 : 0;
    CHECK_FALSE(fs::exists(project.path() / first));
  }
  CHECK(kept == 1);
}
#endif
