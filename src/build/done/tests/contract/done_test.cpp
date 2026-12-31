// The verdict of Karkas on a piece of work (docs/adr/0123): from what was found, without a build and without a program.
#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/build/done.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using build::Done;
using build::Found;
using build::Seen;
using List = std::vector<std::string>;

namespace {

project::Issue issue(const std::string& code, char severity, const std::string& block) {
  return {code, severity, block, "what " + code + " says", {"blocks/" + block + "/block.ksl", 3, 1}};
}

// Built, tested, started, a window with something in it.
Found good() {
  Found f;
  f.changed = {"scene"};
  f.tests.build_ok = f.tests.ok = true;
  f.look.started = true;
  f.look.window = Seen::Something;
  return f;
}

List kinds(const Done& d) {
  List out;
  for (const auto& m : d.missing) out.push_back(m.block.empty() ? m.kind : m.kind + " " + m.block);
  return out;
}

bool noted(const Done& d, const std::string& words) {
  return std::ranges::any_of(d.notes, [&](const std::string& n) { return base::contains(n, words); });
}

build::BlockTests failing(const std::string& block) {
  build::BlockTests t;
  t.block = block;
  t.contract = {1, 2};
  t.failures = {"contract: it draws (scene_test.cpp:12)"};
  return t;
}

}  // namespace

TEST_CASE("done: nothing wrong is done, and says so") {
  const auto d = build::judge(good());
  CHECK(d.ok());
  CHECK(d.notes.empty());
  CHECK(build::to_text(d) == "DONE\n");
  CHECK_FALSE(Done{}.ok());  // nobody looked
}

TEST_CASE("done: what the task brought holds it, what was there before is a note") {
  auto f = good();
  f.now = {issue("D10", 'W', "app"), issue("D13", 'W', "ui"), issue("E03", 'E', "scene"), issue("W04", 'W', "scene")};
  auto d = build::judge(f);
  CHECK(kinds(d) == List{"errors scene", "stub app", "no-body ui"});
  CHECK_MESSAGE(base::contains(d.missing[0].text, "E03 what E03 says (blocks/scene/block.ksl:3)"), d.missing[0].text);
  f.before = f.now;
  d = build::judge(f);
  CHECK(d.ok());
  REQUIRE(d.notes.size() == 1);
  CHECK_MESSAGE(base::contains(d.notes[0], "1 D10, 1 D13, 1 E03"), d.notes[0]);
}

TEST_CASE("done: tests that fail, those with a ticket are known") {
  auto f = good();
  f.tests.ok = false;
  f.tests.blocks = {failing("scene"), failing("shop")};
  f.known = {"shop"};
  const auto d = build::judge(f);
  CHECK(kinds(d) == List{"tests scene"});
  CHECK_MESSAGE(base::contains(d.missing[0].text, "it draws"), d.missing[0].text);
  CHECK(noted(d, "shop"));
  f.tests.blocks.clear();  // a command of its own that names no block
  f.tests.text = "build ok; tests (npm test): FAILED (exit 1)\n3 failed\n";
  CHECK(kinds(build::judge(f)) == List{"tests"});
}

TEST_CASE("done: a build that failed is one thing, nothing behind it is asked") {
  auto f = good();
  f.tests.build_ok = f.tests.ok = false;
  f.tests.errors = {"scene.cpp:3: error: expected ;"};
  f.tests.broken = {"scene"};
  f.no_tests = {"scene"};
  f.look = {};
  f.look.crashed = true;
  auto d = build::judge(f);
  CHECK(kinds(d) == List{"build scene"});
  CHECK_MESSAGE(base::contains(d.missing[0].text, "expected ;"), d.missing[0].text);
  f = good();
  f.tests.cut = "it wrote nothing for 600 s";
  d = build::judge(f);
  CHECK(kinds(d) == List{"build"});
  CHECK(base::contains(d.missing[0].text, "600 s"));
}

TEST_CASE("done: a changed block without a real test is untested, another one is a note") {
  auto f = good();
  f.no_tests = {"scene", "old"};
  f.idle_tests = {{"scene", "blocks/scene/tests/scene_test.cpp"}, {"old", "blocks/old/tests/old_test.cpp"}};
  f.left_out = {{"scene", "blocks/scene/tests/b_test.cpp"}, {"old", "blocks/old/tests/b_test.cpp"}};
  const auto d = build::judge(f);
  CHECK(kinds(d) == List{"untested scene", "untested scene", "untested scene"});
  CHECK(d.notes.size() == 3);
  CHECK(noted(d, "blocks/old/tests/old_test.cpp"));
}

TEST_CASE("done: a designed block without code holds who builds the design, not who repairs a line") {
  auto f = good();
  f.unwritten = {"music", "shop"};
  auto d = build::judge(f);
  CHECK(d.ok());
  CHECK(noted(d, "music, shop"));
  f.building = true;
  d = build::judge(f);
  CHECK(kinds(d) == List{"unwritten music", "unwritten shop"});
}

TEST_CASE("done: a crash and an empty window hold, anything else about the program is told") {
  auto f = good();
  f.look = {.started = true, .crashed = true, .ended = true, .exit_code = 139, .window = std::nullopt, .why = "", .output = "loading\nno font"};
  auto d = build::judge(f);
  CHECK(kinds(d) == List{"start"});
  CHECK_MESSAGE(base::contains(d.missing[0].text, "no font"), d.missing[0].text);
  f = good();
  f.look.window = Seen::Empty;
  CHECK(kinds(build::judge(f)) == List{"empty-window"});
  f.look = {.started = true, .crashed = false, .ended = true, .exit_code = 2, .window = std::nullopt, .why = "", .output = "usage: x FILE"};
  d = build::judge(f);
  CHECK(d.ok());
  CHECK(noted(d, "code 2"));
  f.look = {.started = true, .crashed = false, .ended = false, .exit_code = 0, .window = Seen::Nothing, .why = "", .output = ""};
  CHECK(noted(build::judge(f), "opens no window"));
  f.look = {.started = true, .crashed = false, .ended = false, .exit_code = 0, .window = std::nullopt, .why = "no Xvfb on this computer", .output = ""};
  CHECK(noted(build::judge(f), "no Xvfb"));
  f.look = {};
  f.look.why = "[done] start = false";
  d = build::judge(f);
  CHECK(d.ok());
  CHECK(noted(d, "[done] start = false"));
}

TEST_CASE("done: the answer is short however much is missing, and it is kept") {
  Done d;
  d.checked = true;
  for (int i = 0; i < 100; ++i) d.missing.push_back({"stub", "block" + std::to_string(i / 10), std::string(200, 'x')});
  for (int i = 0; i < 9; ++i) d.missing.push_back({"untested", "scene" + std::to_string(i), std::string(3000, 'y')});
  d.notes = {"a note"};
  const auto text = build::to_text(d);
  CHECK(text.starts_with("NOT DONE: 109 things\n- [stub] block0: xxx"));
  CHECK(text.size() <= 3000);
  // A hundred of one kind hide no other kind.
  CHECK_MESSAGE(base::contains(text, "\n- [stub] 96 more, in block0, block1, block2, block3, block4, block5 and 4 more\n- [untested] scene0: yyy"), text);
  CHECK_MESSAGE(base::contains(text, "[untested] 5 more, in scene4, scene5, scene6, scene7, scene8\n"), text);
  CHECK(text.ends_with("\nnote: a note\n"));
  TempDir t{"done"};
  d.since = "S-0003";
  d.fingerprint = "abc";
  d.at = 5;
  REQUIRE(build::save_done(t.path(), d));
  const auto back = build::last_done(t.path());
  REQUIRE(back);
  CHECK(back->missing == d.missing);
  CHECK(back->notes == d.notes);
  CHECK(back->since == "S-0003");
  CHECK(back->fingerprint == "abc");
  CHECK_FALSE(back->ok());
  write(t / ".karkas/cache/done.json", "{broken");
  CHECK_FALSE(build::last_done(t.path()));
}

TEST_CASE("done: the work of several chats is measured from where the first of them began") {
  TempDir t{"began"};
  Env data{"XDG_DATA_HOME", (t.path() / "data").string()};
  const auto root = t / "game";
  write(root / "project.ksl", "@project game\nlang    python\n");
  CHECK(build::work_began(root).empty());
  const auto take = [&](const std::string& chat, const std::string& text) {
    write(root / "a.py", text);
    auto s = edit::take_snapshot(root, "", chat);
    REQUIRE(s);
    return s->id;
  };
  take("one", "1");
  const auto one = take("one", "2");
  CHECK(build::work_began(root) == one);
  take("two", "3");
  const auto two = take("two", "4");
  CHECK(build::work_began(root) == one);
  CHECK(take("one", "5") != two);
  CHECK(build::work_began(root) == two);
}
