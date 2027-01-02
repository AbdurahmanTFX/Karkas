// The verdict of Karkas on a piece of work (docs/adr/0123): from what was found, without a build and without a program.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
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

TEST_CASE("done: a changed block whose tests nobody ran is untested, whatever the others say (T-0022)") {
  auto f = good();
  f.tests.not_tested = {{"scene", "all its tests are skipped"}, {"old", "nobody knows how its tests run"}};
  const auto d = build::judge(f);
  CHECK(kinds(d) == List{"untested scene"});
  REQUIRE(d.missing.size() == 1);
  CHECK_MESSAGE(base::contains(d.missing[0].text, "all its tests are skipped"), d.missing[0].text);
  CHECK(noted(d, "old: nobody knows how its tests run"));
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
  // It is there once `uses` told something of the chat.
  [[nodiscard]] std::filesystem::path transcript(const std::string& chat) const { return t.path() / (chat + ".jsonl"); }
  [[nodiscard]] std::string input(const std::string& chat, const std::string& prompt = "") const {
    return nlohmann::json{{"session_id", chat}, {"prompt", prompt}, {"transcript_path", transcript(chat).string()}}.dump();
  }
  std::string says(const std::string& prompt, const std::string& chat = "c1") const { return build::message_came(root, input(chat, prompt)); }
  [[nodiscard]] std::string ends(const std::string& chat = "c1") const { return build::turn_ends(root, cfg, input(chat)); }
  // A line of the transcript, as Claude Code writes them; `ago` seconds old.
  void uses(const std::string& chat, const std::string& tool, const nlohmann::json& with, std::int64_t ago = 0) const {
    const auto at = static_cast<std::time_t>(base::unix_now() - ago);
    char time[32];
    std::strftime(time, sizeof time, "%Y-%m-%dT%H:%M:%S.500Z", std::gmtime(&at));
    const nlohmann::json line = {{"type", "assistant"}, {"timestamp", time}, {"message", {{"content", {{{"type", "tool_use"}, {"id", "x"}, {"name", tool}, {"input", with}}}}}}};
    std::ofstream(transcript(chat), std::ios::app) << line.dump() << "\n";
  }
  [[nodiscard]] std::string file(const std::string& path) const { return (root / path).string(); }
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

TEST_CASE("hold: what an earlier message left open is still the work, until a check passed") {
  AtWork w;
  CHECK(build::work_began(w.root).empty());
  w.says("a shop");
  write(w.root / "blocks/app/app.py", "print(2)\n");
  w.says("go on");  // the turn was broken off: nobody asked anything at its end
  CHECK(build::work_began(w.root) == "S-0001");
  write(w.root / "blocks/app/app.py", "print(3)\n");
  CHECK_FALSE(w.ends().empty());
  CHECK_FALSE(w.ends().empty());
  CHECK(nlohmann::json::parse(w.ends()).contains("systemMessage"));
  w.says("leave it so, now the menu");
  CHECK(w.ends().empty());  // this turn changed nothing
  w.says("the menu");
  CHECK(build::work_began(w.root) == "S-0001");
  write(w.root / "blocks/app/app.py", "print(4)\n");
  w.checked(true);
  CHECK(w.ends().empty());
  w.says("another colour");
  CHECK(build::work_began(w.root) == edit::snapshots(w.root)->front().id);
  CHECK(w.ends().empty());
  write(w.root / "blocks/app/app.py", "print('mine')\n");  // the person
  w.says("and a third");
  CHECK(build::work_began(w.root) == edit::snapshots(w.root)->front().id);
}

TEST_CASE("hold: a chat that goes on after a turn that changed nothing is measured from its message") {
  AtWork w;
  w.says("a shop");
  CHECK(w.ends().empty());
  write(w.root / "blocks/app/app.py", "print(2)\n");  // it was woken, by a program it had started
  CHECK_FALSE(w.ends().empty());
  REQUIRE(edit::take_snapshot(w.root, "a task of another client", "mcp-1"));
  CHECK(build::work_began(w.root) == "S-0001");
}

TEST_CASE("hold: work that was handed to another AI does not begin the work anew") {
  AtWork w;
  REQUIRE(edit::take_snapshot(w.root, "a task of another client", "mcp-1"));
  write(w.root / "blocks/app/app.py", "print(2)\n");
  REQUIRE(edit::take_snapshot(w.root, "before Claude Code works on app", "hand"));
  CHECK(build::work_began(w.root) == "S-0001");
  AtWork alone;  // started by the person, nothing was before
  REQUIRE(edit::take_snapshot(alone.root, "before Claude Code works on app", "hand"));
  CHECK(build::work_began(alone.root) == "S-0001");
}

TEST_CASE("hold: the work of several chats is measured from where the first of them began") {
  AtWork w;
  w.says("a shop", "one");
  write(w.root / "blocks/app/app.py", "print(2)\n");
  w.says("a menu", "two");
  write(w.root / "blocks/app/app.py", "print(3)\n");
  w.says("and a list", "two");
  CHECK(build::work_began(w.root) == "S-0001");
  w.checked(true);
  CHECK(w.ends("one").empty());
  w.says("thanks", "one");
  CHECK(build::work_began(w.root) == "S-0002");  // where the other one began
}

TEST_CASE("hold: a chat answers for what it did, not for another chat or the person") {
  AtWork w;
  w.says("a shop", "one");
  w.says("what is this?", "two");
  write(w.root / "blocks/app/app.py", "print(2)\n");
  w.uses("one", "Edit", {{"file_path", w.file("blocks/app/app.py")}});
  w.uses("two", "Read", {{"file_path", w.file("blocks/app/app.py")}});
  w.uses("two", "Bash", {{"command", "cd /x && grep -rn 'print' blocks | head -3; git log --oneline 2>/dev/null"}});
  w.uses("two", "mcp__karkas__kk_view", {{"block", "app"}});
  CHECK(w.ends("two").empty());
  CHECK_FALSE(w.ends("one").empty());
  // What may have written, may have written what no other one names.
  w.uses("two", "Bash", {{"command", "sed -i s/2/3/ blocks/app/app.py"}});
  CHECK(w.ends("two").empty());
  write(w.root / "blocks/app/menu.py", "x = 1\n");
  CHECK_FALSE(w.ends("two").empty());
  // What it wrote before the message is not of this turn.
  w.says("and this?", "three");
  w.uses("three", "Write", {{"file_path", w.file("blocks/app/more.py")}}, 3600);
  write(w.root / "blocks/app/more.py", "x = 1\n");
  CHECK(w.ends("three").empty());
  w.uses("three", "Write", {{"file_path", w.file("blocks/app/more.py")}});
  CHECK_FALSE(w.ends("three").empty());
}

TEST_CASE("hold: a question belongs to the chat that asks it") {
  AtWork w;
  w.says("a shop", "one");
  w.says("a menu", "two");
  write(w.root / "blocks/app/app.py", "print(2)\n");
  write(w.root / "blocks/app/menu.py", "x = 1\n");
  w.uses("one", "Write", {{"file_path", w.file("blocks/app/app.py")}});
  w.uses("two", "Write", {{"file_path", w.file("blocks/app/menu.py")}});
  w.uses("one", "mcp__karkas__kk_done", {{"ask", "cards or cash?"}});
  Done d;
  d.ask = "cards or cash?";
  d.at = base::unix_now();
  REQUIRE(build::save_done(w.root, d));
  CHECK(w.ends("one").empty());
  CHECK_FALSE(w.ends("two").empty());
}

TEST_CASE("hold: a message whose project could not be kept says so to the person") {
  AtWork w;
  CHECK(w.says("a shop").empty());
  write(w.t.path() / "elsewhere/karkas/snapshots", "a file where the folder has to be\n");
  const Env data{"XDG_DATA_HOME", (w.t.path() / "elsewhere").string()};
  const auto said = nlohmann::json::parse(w.says("a menu"));
  CHECK_MESSAGE(base::contains(said["systemMessage"].get<std::string>(), "karkas undo"), said.dump());
}

TEST_CASE("hold: a text written after the check does not ask for another one") {
  AtWork w;
  w.says("a shop");
  write(w.root / "blocks/app/app.py", "print(2)\n");
  w.checked(true);
  write(w.root / "README.md", "# Shop\n");
  CHECK(w.ends().empty());
  write(w.root / "CMakeLists.txt", "project(shop)\n");  // no text about it
  CHECK_FALSE(w.ends().empty());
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
