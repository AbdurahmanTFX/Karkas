#include <doctest/doctest.h>

#include <algorithm>

#include "kk/base/text.hpp"
#include "kk/build/repair.hpp"
#include "kk/build/runner.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

// The platformer in small: level and physics use shared.types, player uses physics and level, app wires them.
project::Schema platformer(const test::TempDir& d) {
  test::write(d / "project.ksl", "@project game\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  auto card = [&](const std::string& id, const std::string& text) {
    test::write(d / ("blocks/" + base::replace_all(id, ".", "/") + "/block.ksl"), "@block " + id + "\npurpose p\n" + text);
  };
  card("shared", "kind group\n");
  card("shared.types", "kind shared\nthread any\nout vec Vec\n");
  card("level", "kind leaf\nthread main\nout map Map\nfn load() -> int\nuse shared.types\n");
  card("physics", "kind leaf\nthread main\nfn move() -> int\nuse shared.types\n");
  card("player", "kind leaf\nthread main\nin map Map from=level:map link=data\nfn update() -> int\ncall physics:move\nuse shared.types\n");
  card("audio", "kind leaf\nthread main\nfn play() -> void\n");
  card("app", "kind entry\nthread main\ncall player:update\n");
  auto s = project::load_schema(d.path());
  REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
  return *s;
}

build::TestRun broken(std::vector<std::string> blocks) {
  build::TestRun r;
  r.build_ok = blocks.empty();
  r.ok = blocks.empty();
  r.broken = std::move(blocks);
  return r;
}

build::BlockTests tests(const std::string& block, std::vector<std::string> failures) {
  build::BlockTests t;
  t.block = block;
  t.failures = std::move(failures);
  return t;
}

using Names = std::vector<std::string>;

}  // namespace

TEST_CASE("repair: a block that was broken before, or uses one that was, is no regression (ADR 0085)") {
  test::TempDir d{"regress"};
  const auto s = platformer(d);
  const auto before = build::baseline_of(broken({"level", "shared.types"}));
  CHECK(before.known);
  // types is fixed: level is still broken, and player, which used the broken types, shows its own errors only now.
  CHECK(build::regressions(s, before, broken({"level", "player"})).empty());
  // audio uses neither: it was whole.
  const auto r = build::regressions(s, before, broken({"level", "audio"}));
  REQUIRE(r.size() == 1);
  CHECK(r[0].text == "audio does not build any more");
  // Nothing known before: nothing to compare with.
  CHECK(build::regressions(s, build::Baseline{}, broken({"audio"})).empty());
}

TEST_CASE("repair: a test case that failed before is no regression, wherever its line moved, a new one is") {
  test::TempDir d{"regress_tests"};
  const auto s = platformer(d);
  build::TestRun was;
  was.build_ok = true;
  was.blocks = {tests("audio", {"unit: plays a cue (blocks/audio/tests/unit/a.cpp:10)"})};
  const auto before = build::baseline_of(was);
  build::TestRun now = was;
  now.blocks = {tests("audio", {"unit: plays a cue (blocks/audio/tests/unit/a.cpp:14)"})};
  CHECK(build::regressions(s, before, now).empty());
  now.blocks.push_back(tests("physics", {"contract: stops at a wall (blocks/physics/tests/contract/p.cpp:3)"}));
  const auto r = build::regressions(s, before, now);
  REQUIRE(r.size() == 1);
  CHECK(r[0].text == "physics: contract: stops at a wall (blocks/physics/tests/contract/p.cpp:3) fails");
}

TEST_CASE("repair: a build that fails without naming a block is a regression only when it was whole before") {
  test::TempDir d{"regress_cmake"};
  const auto s = platformer(d);
  build::TestRun now;
  now.build_summary = "CMake Error at cmake/user.cmake:3 (find_package): Could not find raylib";
  const auto r = build::regressions(s, build::baseline_of(broken({})), now);
  REQUIRE(r.size() == 1);
  CHECK(base::contains(r[0].text, "Could not find raylib"));
  CHECK(build::regressions(s, build::baseline_of(now), now).empty());
}

TEST_CASE("repair: a check that was ended before its end excuses nothing and says nothing (ADR 0100)") {
  test::TempDir d{"cut"};
  const auto s = platformer(d);
  build::TestRun ended;
  ended.build_ok = true;
  ended.cut = "it wrote nothing for 600 s";
  ended.text = "build ok; tests (ctest): NOT FINISHED: it wrote nothing for 600 s\nthe player waits for a wall\n";
  build::TestRun fails;
  fails.build_ok = true;
  fails.text = "build ok; tests (ctest): FAILED (exit 8)\n";

  // Before the ticket: nobody knows what failed then, so what fails now is looked at.
  const auto before = build::baseline_of(ended);
  CHECK(before.known);
  CHECK(before.cut == "it wrote nothing for 600 s");
  const auto r = build::regressions(s, before, fails);
  REQUIRE(r.size() == 1);
  CHECK(base::contains(r[0].text, "the tests fail: "));

  // After it: they do not fail, they do not end; when they did not end before either, it is not the ticket's doing.
  const auto after = build::regressions(s, build::baseline_of(broken({})), ended);
  REQUIRE(after.size() == 1);
  CHECK(after[0].block.empty());
  CHECK_MESSAGE(after[0].text.starts_with("the tests do not end any more: it wrote nothing for 600 s"), after[0].text);
  CHECK_MESSAGE(base::contains(after[0].text, "the player waits for a wall"), after[0].text);
  CHECK(build::regressions(s, before, ended).empty());
  ended.build_ok = false;
  const auto build = build::regressions(s, build::baseline_of(broken({})), ended);
  REQUIRE(build.size() == 1);
  CHECK_MESSAGE(build[0].text.starts_with("the build does not end any more: "), build[0].text);

  // No word about a block is no good word.
  CHECK(build::block_ok(fails, "audio"));
  ended.build_ok = true;
  CHECK_FALSE(build::block_ok(ended, "audio"));
}

TEST_CASE("repair: a plan's blocks go after the blocks they use, the rest keeps its order (ADR 0085)") {
  test::TempDir d{"order"};
  const auto s = platformer(d);
  CHECK(build::dependency_order(s, {"player", "audio", "physics", "shared.types"}) == Names{"audio", "shared.types", "physics", "player"});
  CHECK(build::dependency_order(s, {"audio", "level"}) == Names{"audio", "level"});
  CHECK(build::dependency_order(s, {"app", "player"}) == Names{"player", "app"});
  CHECK(build::dependency_order(s, {"player"}) == Names{"player"});
  CHECK(build::dependency_order(s, {}).empty());
}

TEST_CASE("repair: blocks that use each other are sent once each, in the given order") {
  test::TempDir d{"cycle"};
  test::write(d / "project.ksl", "@project ring\nlang cpp\n");
  test::write(d / "blocks/a/block.ksl", "@block a\npurpose p\nkind leaf\nthread main\nfn f() -> int\ncall b:g\n");
  test::write(d / "blocks/b/block.ksl", "@block b\npurpose p\nkind leaf\nthread main\nfn g() -> int\ncall a:f\n");
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  CHECK(build::dependency_order(*s, {"b", "a"}) == Names{"b", "a"});
  CHECK(build::dependency_order(*s, {"a", "b"}) == Names{"a", "b"});
}

TEST_CASE("repair: the errors of a build stand under their blocks, the linker's at the end, a noisy block leaves room") {
  test::TempDir d{"errors"};
  const auto s = platformer(d);
  auto run = broken({"level", "player"});
  for (int i = 0; i < 50; ++i) run.errors.push_back("blocks/player/impl/player.cpp:" + std::to_string(i) + ":1: error: e");
  run.errors.push_back("blocks/level/impl/level.cpp:3:10: fatal error: level.hpp: No such file or directory");
  run.errors.push_back("app.cpp:(.text+0x9): undefined reference to `window::launch()'");
  const auto text = build::errors_by_block(s, run, 20);
  const auto level = text.find("== level"), player = text.find("== player"), other = text.find("== no block's file");
  REQUIRE(level != std::string::npos);
  REQUIRE(player != std::string::npos);
  REQUIRE(other != std::string::npos);
  CHECK(level < player);  // player uses level
  CHECK(player < other);
  CHECK(base::contains(text, "level.hpp: No such file"));
  CHECK(base::contains(text, "undefined reference to `window::launch()'"));
  CHECK(base::contains(text, "more"));
  const auto lines = base::split(text, '\n');
  CHECK(lines.size() <= 26);
}

TEST_CASE("repair: the tickets of the platformer ask for the build and nothing else (ADR 0085)") {
  using build::BuildAsk;
  for (const char* t : {"собери проект, подготовь сборку", "собери проект и билд", "cборка не удается, исправь", "исправь ошибки до полной сборки",
                        "Собери игру и запусти!", "fix the errors until it builds", "Build the project", "the build fails, please fix it"}) {
    CHECK_MESSAGE(build::build_ask(t) == build::BuildAsk::Only, t);
  }
  for (const char* t : {"собери проект и добавь врагов", "make the build faster", "добавь меню и почини сборку"}) {
    CHECK_MESSAGE(build::build_ask(t) == build::BuildAsk::Also, t);
  }
  for (const char* t : {"сделай запуск окна", "player jumps too high", "исправь ошибку в прыжке", "", "fix all errors"}) {
    CHECK_MESSAGE(build::build_ask(t) == build::BuildAsk::No, t);
  }
}

TEST_CASE("repair: a session made progress when an error is gone, not when its line moved") {
  const std::vector<std::string> was = {"blocks/a/impl/a.cpp:3:1: error: x", "blocks/a/impl/a.cpp:9:1: error: y"};
  CHECK_FALSE(build::made_progress(was, {"blocks/a/impl/a.cpp:5:1: error: x", "blocks/a/impl/a.cpp:11:1: error: y", "more"}));
  CHECK(build::made_progress(was, {"blocks/a/impl/a.cpp:5:1: error: x", "blocks/b/impl/b.cpp:1:1: error: uncovered"}));
  CHECK(build::made_progress(was, {}));
}

TEST_CASE("repair: a page finds the file that lies elsewhere, when one file only has that name (ADR 0088)") {
  test::TempDir d{"fix_pages"};
  test::write(d / "project.ksl", "@project pigs\nidea    pigs\nlang    html css javascript\n");
  auto card = [&](const std::string& id, const std::string& kind) {
    test::write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose p\nkind    " + kind + "\nthread  any\n");
  };
  card("app", "entry");
  card("theme", "leaf");
  card("gallery", "leaf");
  test::write(d / "blocks/theme/theme.css", "body {}\n");
  test::write(d / "blocks/gallery/show.js", "function show() {}\n");
  test::write(d / "blocks/gallery/twice.js", "a\n");
  test::write(d / "blocks/theme/twice.js", "b\n");
  const std::string page =
      "<html><head>\n<link rel=\"stylesheet\" href=\"theme.css\">\n<script src='../../gallery/show.js'></script>\n"
      "<script src=\"twice.js\"></script>\n<script src=\"nowhere.js\"></script>\n<p>theme.css</p></head></html>\n";
  test::write(d / "blocks/app/index.html", page);
  auto schema = project::load_schema(d.path());
  REQUIRE(schema);
  auto fixed = build::fix_simple(*schema, {});
  CHECK(fixed.size() == 2);
  auto now = test::read(d / "blocks/app/index.html");
  CHECK(base::contains(now, "href=\"../theme/theme.css\""));
  CHECK(base::contains(now, "src='../gallery/show.js'"));
  CHECK(base::contains(now, "src=\"twice.js\""));  // two files of that name: the program does not guess
  CHECK(base::contains(now, "src=\"nowhere.js\""));
  CHECK(base::contains(now, "<p>theme.css</p>"));
  CHECK(build::fix_simple(*schema, {}).empty());
}

TEST_CASE("repair: a test is no file a page may mean, whatever the project calls the folder of its tests (T-0019, ADR 0100)") {
  test::TempDir d{"fix_own"};
  test::write(d / "project.ksl", "@project pigs\nidea    pigs\nlang    html css javascript\ndirs    blocks=src tests=checks mocks=fakes\n");
  for (const std::string id : {"app", "gallery"}) test::write(d / ("src/" + id + "/block.ksl"), "@block " + id + "\npurpose p\nkind    leaf\nthread  any\n");
  test::write(d / "src/gallery/show.js", "function show() {}\n");
  test::write(d / "src/gallery/checks/unit/show.js", "show();\n");
  test::write(d / "src/app/fakes/show.js", "function show() {}\n");
  test::write(d / "src/app/index.html", "<html><head>\n<script src=\"show.js\"></script>\n</head></html>\n");
  const auto schema = project::load_schema(d.path());
  REQUIRE(schema);
  CHECK(build::fix_simple(*schema, {}).size() == 1);
  CHECK_MESSAGE(base::contains(test::read(d / "src/app/index.html"), "src=\"../gallery/show.js\""), test::read(d / "src/app/index.html"));
}
