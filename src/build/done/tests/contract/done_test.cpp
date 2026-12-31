// The verdict of Karkas on a piece of work (docs/adr/0123): from what was found, without a build and without a program.
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/done.hpp"
#include "kk/build/hold.hpp"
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

TEST_CASE("hold: a turn ends when nothing was changed, it was checked or the user is asked, two times it does not") {
  using enum build::Hold;
  CHECK(build::hold({.tool = true, .changed = false}) == Go);
  CHECK(build::hold({.tool = true, .changed = true}) == Keep);
  CHECK(build::hold({.tool = true, .changed = true, .held = 1}) == Keep);
  CHECK(build::hold({.tool = true, .changed = true, .held = 2}) == Tell);
  CHECK(build::hold({.tool = true, .changed = true, .passed = true, .held = 1}) == Go);
  CHECK(build::hold({.tool = true, .changed = true, .asked = true}) == Go);
  CHECK(build::hold({.tool = false, .changed = true}) == Go);
}

namespace {

// A project at work in a chat, as the hooks of the client see it.
struct AtWork {
  TempDir t{"hooks"};
  Env data{"XDG_DATA_HOME", (t.path() / "data").string()};
  std::filesystem::path root = t / "game";
  project::Config cfg;
  AtWork() {
    write(root / "project.ksl", "@project game\nlang    python\n");
    write(root / "blocks/app/app.py", "print(1)\n");
    cfg.agents_mode = "tool";
  }
  void says(const std::string& prompt, const std::string& chat = "c1") const {
    build::message_came(root, nlohmann::json{{"session_id", chat}, {"prompt", prompt}, {"hook_event_name", "UserPromptSubmit"}}.dump());
  }
  [[nodiscard]] std::string ends(const std::string& chat = "c1") const { return build::turn_ends(root, cfg, nlohmann::json{{"session_id", chat}}.dump()); }
  void checked(bool ok) const {
    Done d;
    d.checked = true;
    if (!ok) d.missing = {{"stub", "app", "the card calls scene:draw, the code never does"}};
    d.fingerprint = *edit::fingerprint(root);
    d.at = 1;
    REQUIRE(build::save_done(root, d));
  }
};

}  // namespace

TEST_CASE("hold: a message takes a snapshot, a turn that changed code waits for the check") {
  AtWork w;
  w.says("make the scene blue\nand the rest too");
  const auto all = edit::snapshots(w.root);
  REQUIRE(all->size() == 1);
  CHECK(all->front().label == "make the scene blue");
  CHECK(all->front().chat == "c1");
  CHECK(w.ends().empty());  // a question of the user, answered
  write(w.root / "notes.md", "what was said\n");
  write(w.root / ".karkas/changes/C-0001.ksl", "@change C-0001\n");
  CHECK(w.ends().empty());  // no code: a text, a proposal that waits
  write(w.root / "blocks/app/app.py", "print(2)\n");
  auto j = nlohmann::json::parse(w.ends());
  CHECK(j["decision"] == "block");
  CHECK_MESSAGE(base::contains(j["reason"].get<std::string>(), "kk_done(summary)"), j.dump());
  w.checked(false);
  j = nlohmann::json::parse(w.ends());
  CHECK(j["decision"] == "block");
  CHECK_MESSAGE(base::contains(j["reason"].get<std::string>(), "[stub] app: the card calls scene:draw"), j.dump());
  j = nlohmann::json::parse(w.ends());  // the third time the user is told
  CHECK_FALSE(j.contains("decision"));
  CHECK_MESSAGE(base::contains(j["systemMessage"].get<std::string>(), "[stub] app"), j.dump());
  // The next message counts anew, and only what comes after it.
  w.says("thanks");
  CHECK(w.ends().empty());
  write(w.root / "blocks/app/app.py", "print(3)\n");
  CHECK(nlohmann::json::parse(w.ends())["decision"] == "block");
  w.checked(true);
  CHECK(w.ends().empty());
  write(w.root / "blocks/app/app.py", "print(4)\n");  // checked before this
  CHECK_FALSE(w.ends().empty());
}

TEST_CASE("hold: the AI may stop with a question, and a chat is measured from its own message") {
  AtWork w;
  w.says("a shop", "c1");
  write(w.root / "blocks/app/app.py", "print(2)\n");
  w.says("what is this?", "c2");
  CHECK(w.ends("c2").empty());  // it changed nothing, the other one did
  CHECK_FALSE(w.ends("c1").empty());
  Done d;
  d.ask = "cards or cash?";
  d.at = 1;  // of a turn long ago
  REQUIRE(build::save_done(w.root, d));
  CHECK_FALSE(w.ends("c1").empty());
  w.says("go on", "c1");
  write(w.root / "blocks/app/app.py", "print(3)\n");
  d.at = base::unix_now();
  REQUIRE(build::save_done(w.root, d));
  CHECK(w.ends("c1").empty());
}

TEST_CASE("hold: what cannot be read stands in nobody's way") {
  AtWork w;
  build::message_came(w.root, "not json");
  build::message_came(w.root, "[]");
  CHECK(edit::snapshots(w.root)->empty());
  write(w.root / "blocks/app/app.py", "print(2)\n");
  CHECK(build::turn_ends(w.root, w.cfg, "").empty());
  CHECK(w.ends("never seen").empty());
  w.says("x", "../../out");  // the id of a chat is no path
  write(w.root / "blocks/app/app.py", "print(5)\n");
  CHECK_FALSE(w.ends("../../out").empty());
  w.cfg.agents_mode = "mcp";
  CHECK(w.ends("../../out").empty());
}

TEST_CASE("work: the blocks changed since the snapshot the work began with, and whether the last answer still counts (ADR 0123)") {
  const TempDir dir;
  const Env data("XDG_DATA_HOME", (dir / "kept").string());
  const auto root = dir / "p";
  const auto card = [&](const std::string& id) { write(root / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose does " + id + "\nkind    leaf\nthread  main\nfn      run() -> int\n"); };
  write(root / "project.ksl", "@project p\nlang    python\n");
  card("scene");
  card("menu");
  write(root / "blocks/scene/scene.py", "def run():\n    return 1\n");
  write(root / "blocks/scene/art.txt", "x\n");
  const auto now = [&] { return build::work_now(root, *project::load_schema(root)); };

  auto w = now();
  CHECK(w.snapshots.empty());
  CHECK(w.since.empty());
  CHECK(w.files == 0);
  CHECK_FALSE(w.done);

  const auto kept = edit::take_snapshot(root, "longer", "chat");
  REQUIRE(kept);
  Done d;
  d.checked = true;
  d.fingerprint = *edit::fingerprint(root);
  REQUIRE(build::save_done(root, d));
  w = now();
  REQUIRE(w.snapshots.size() == 1);
  CHECK(w.since == kept->id);
  CHECK(w.touched.empty());
  REQUIRE(w.done);
  CHECK_FALSE(w.done_is_old);

  write(root / "blocks/scene/scene.py", "def run():\n    return 2\n");
  std::filesystem::remove(root / "blocks/scene/art.txt");  // gone: its folder says whose it was
  write(root / "blocks/menu/menu.py", "def run():\n    return 1\n");
  write(root / "readme.txt", "x\n");
  write(root / ".karkas/tickets/T-0001.ksl", "@ticket T-0001\n");
  w = now();
  CHECK(w.touched == List{"menu", "scene"});
  CHECK(w.files == 4);
  CHECK(w.outside == 1);
  CHECK(w.done_is_old);
}
