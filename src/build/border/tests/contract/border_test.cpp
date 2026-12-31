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
  CHECK(s.is == AtBorder::NoRun);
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
  CHECK(read(p.root / "node_modules/plus/plus.sh") == "echo +\n");
  CHECK(build::check_borders(p.root, edit::take_snapshot(p.root, "next").value().id, {"sum"}));
  CHECK(read(p.root / "node_modules/plus/plus.sh") == "echo +\n");  // the old code went, what it led to did not
}

TEST_CASE("border: the old code is asked once, again when the test is another one") {
  const Piece p;
  const auto count = (p.t / "count").string();
  p.card("border  \"echo x >> " + count + "; sh add.sh 1 1\"");
  CHECK(p.look().is == AtBorder::Same);
  CHECK(read(count) == "x\nx\nx\n");  // the old code, the old code without the piece, the present one
  write(p.root / "add.sh", "echo 5\n");
  CHECK(p.look().is == AtBorder::Same);
  CHECK(read(count) == "x\nx\nx\nx\n");  // only here
  write(p.root / "tests/border/sum/more.sh", "true\n");
  CHECK(p.look().is == AtBorder::Same);
  CHECK(read(count) == "x\nx\nx\nx\nx\nx\nx\n");
}

TEST_CASE("border: a test that passes without the piece holds nothing") {
  const Piece p;
  p.card("border  \"true\"");
  CHECK(p.look().is == AtBorder::Blind);
  CHECK(p.look().is == AtBorder::Blind);
  // An installed package that leads to the present code, whatever folder the test runs in.
  write(p.root / ".venv/add.sh", "sh '" + (p.root / "add.sh").generic_string() + "' \"$@\"\n");
  write(p.root / "tests/border/sum/test.sh", "test \"$(sh .venv/add.sh 2 3)\" = 6\n");
  p.card("border  \"sh tests/border/sum/test.sh\"");
  write(p.root / "add.sh", "echo 6\n");
  CHECK(p.look().is == AtBorder::Blind);
  CHECK(read(p.root / "add.sh") == "echo 6\n");
  write(p.root / "tests/border/sum/test.sh", "test \"$(sh add.sh 2 3)\" = 5\n");
  CHECK(p.look().is == AtBorder::Changed);  // the old code is whole again
}

TEST_CASE("border: a test that fails on both sides did not run, and is asked again") {
  const Piece p;
  const auto tool = p.t / "tool.sh";
  p.card("border  \"sh " + tool.generic_string() + " && sh tests/border/sum/test.sh\"");
  CHECK(p.look().is == AtBorder::NoRun);
  write(tool, "true\n");
  CHECK(p.look().is == AtBorder::Same);
}

TEST_CASE("border: a damaged file of answers is no answer") {
  const Piece p;
  CHECK(p.look().is == AtBorder::Same);
  for (const auto& project : fs::directory_iterator(p.t / "data/karkas/old")) {
    write(project.path() / (p.since + ".json"), "{\"sum\": [1]}\n");
    write(project.path() / "accepted.json", "{\"sum\": {\"code\": 4}}\n");
    write(project.path() / "seen.json", "[]\n");
  }
  CHECK(p.look().is == AtBorder::Same);
  write(p.root / "add.sh", "echo 7\n");
  CHECK_FALSE(p.look().accepted);
}

TEST_CASE("border: a person accepts a behaviour that was seen, for exactly this code") {
  const Piece p;
  const auto said = [&](const std::string& id) {
    const auto r = build::accept_border(p.root, id);
    return r ? std::string("accepted") : r.error().message;
  };
  CHECK(said("nobody") == "there is no block nobody");
  CHECK(said("sum") == "karkas done has seen no other behaviour of sum than before, there is nothing to accept");
  write(p.root / "add.sh", "echo 7\n");
  CHECK_FALSE(p.look().accepted);
  write(p.root / "add.sh", "echo 9\n");
  CHECK(said("sum") == "the code of sum is another one than karkas done has seen, let it look again");
  write(p.root / "add.sh", "echo 7\n");
  CHECK(said("sum") == "accepted");
  auto s = p.look();
  CHECK(s.is == AtBorder::Changed);
  CHECK(s.accepted);
  // Its test is changed to the new behaviour: it fails on the old code, as it has to.
  write(p.root / "tests/border/sum/test.sh", "test \"$(sh add.sh 2 3)\" = 7\n");
  s = p.look();
  CHECK(s.is == AtBorder::BadTest);
  CHECK(s.accepted);
  write(p.root / "add.sh", "echo 8\n");
  CHECK_FALSE(p.look().accepted);
}

TEST_CASE("border: what was accepted is what the test said, whoever changes it") {
  Piece p;
  write(p.root / "more.sh", "more=0\n");
  write(p.root / "add.sh", ". ./more.sh\necho $(($1 + $2 + more))\n");
  write(p.root / "tests/border/sum/test.sh", "echo in $(date +%N | cut -c1-3)ms at $1\ntest \"$(sh add.sh 2 3)\" = 5 || { echo it is \"$(sh add.sh 2 3)\"; exit 1; }\n");
  p.card("border  \"sh tests/border/sum/test.sh {out}\"");
  p.since = edit::take_snapshot(p.root, "next").value().id;
  write(p.root / "add.sh", ". ./more.sh\necho $(($1 + $2 + more + 1))\n");
  CHECK_FALSE(p.look().accepted);
  REQUIRE(build::accept_border(p.root, "sum"));
  CHECK(p.look().accepted);
  write(p.root / "other.sh", "echo nothing to do with it\n");
  CHECK(p.look().accepted);
  write(p.root / "more.sh", "more=4\n");
  const auto s = p.look();
  CHECK(s.is == AtBorder::Changed);
  CHECK_FALSE(s.accepted);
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
