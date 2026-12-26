#include <doctest/doctest.h>

#include <filesystem>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/engine.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/text.hpp"
#include "kk/build/testing.hpp"
#include "kk/test/legacy.hpp"
#include "kk/test/support.hpp"
#include "kk/test/scripted.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

namespace {

struct LegacyRig {
  Legacy p;
  test::ScriptedModel model;
  test::FakeTests tests;
  std::unique_ptr<agents::Engine> engine;
  LegacyRig() {
    agents::EngineOptions o;
    o.providers = model.factory();
    o.tests = &tests;
    auto e = agents::Engine::create(p.path(), test::test_config(), o);
    REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
    engine = std::move(*e);
  }
  void plan_world_then_player() {
    model.tool("dispatch", {{"block", "game.world"}, {"difficulty", "S"}, {"why", "walkable tiles"},
                            {"next", json::array({{{"block", "game.player"}, {"difficulty", "S"}, {"why", "the player's speed"}}})}});
  }
  void worker_done(const std::string& what) {
    model.tool("report", {{"status", "done"}, {"fix", what}, {"files", json::array()}, {"api", "unchanged"}});
  }
  std::string ticket() { return test::read(p / ".karkas/tickets/T-0001.ksl"); }
};

struct BehaviourRig {
  Legacy p;
  test::ScriptedModel model;
  test::FakeTests tests;
  std::unique_ptr<agents::Engine> engine;
  BehaviourRig() {
    test::write(p / "tests/HOWTO.md", "A test is a text file with lines `given`, `do` and `expect`.\n");
    test::write(p / "tests/behaviour/walk_test.txt", "given a player on grass\ndo walk 1 s\nexpect x == 1\n");
    auto cfg = test::test_config();
    cfg.test_dir = "tests/behaviour";
    cfg.test_guide = "tests/HOWTO.md";
    cfg.test_command = "true";
    agents::EngineOptions o;
    o.providers = model.factory();
    o.tests = &tests;
    auto e = agents::Engine::create(p.path(), cfg, o);
    REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
    engine = std::move(*e);
  }
  void script_until_the_test() {
    model.tool("dispatch", {{"block", "game.player"}, {"difficulty", "S"}, {"why", "walk slower on mud"}});
    model.tool("report", {{"status", "done"}, {"fix", "the player walks at half speed on mud"}, {"files", json::array()}, {"api", "unchanged"}});
    model.tool("write_file", {{"path", "tests/behaviour/mud_test.txt"}, {"content", "given a player on mud\ndo walk 1 s\nexpect x == 0.5\n"}});
    model.tool("report", {{"status", "done"}, {"files", "tests/behaviour/mud_test.txt"}, {"fix", "half speed on mud"}});
  }
  std::string ticket() { return test::read(p / ".karkas/tickets/T-0001.ksl"); }
};

}  // namespace

TEST_CASE("imported context: a big neighbor class shows its head, labels and the used public members only") {
  Legacy p;
  std::string world = "/* Copyright (c) 2026 by somebody\n   Licensed under the terms of a license (GPL).\n*/\n"
                      "#pragma once\n#include \"../../util/math.h\"\n\n// The island.\nclass World {\npublic:\n"
                      "    void Update(float dt);\n    // Whether a player may stand at p.\n    bool IsWalkable(Vec2 p) const;\n"
                      "    void Draw() const;\n";
  for (int i = 0; i < 80; ++i) world += "    int Unused" + std::to_string(i) + "(int a, int b) const;\n";
  world += "\nprivate:\n    void Helper();\n    float time_ = 0;\n    int secretCounter_ = 0;\n};\n";
  test::write(p / "src/game/hpp/world.hpp", world);
  test::ScriptedModel model;
  test::FakeTests tests;
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), test::test_config(), o);
  REQUIRE(e);
  auto ctx = (*e)->context_for(agents::Role::Worker, "game.player");
  CHECK(base::contains(ctx, "=== src/game/hpp/player.hpp\n"));  // its own header, whole
  CHECK(base::contains(ctx, "=== src/game/hpp/world.hpp ("));    // the neighbor, by its used declarations
  CHECK(base::contains(ctx, "class World {"));
  CHECK(base::contains(ctx, "    // Whether a player may stand at p.\n    bool IsWalkable(Vec2 p) const;"));
  CHECK_FALSE(base::contains(ctx, "Unused7"));
  CHECK_FALSE(base::contains(ctx, "secretCounter_"));
  CHECK_FALSE(base::contains(ctx, "Copyright"));
  CHECK(base::contains(ctx, "the project's own build and tests"));
}

TEST_CASE("imported ticket: the orchestrator gets the likely blocks, one full build runs after the last block") {
  LegacyRig rig;
  rig.plan_world_then_player();
  rig.worker_done("tiles slow the player down");
  rig.worker_done("the player walks at the tile's speed");
  auto r = rig.engine->task("Make the player walk slower on mud tiles of the world");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto t = rig.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  REQUIRE(rig.model.calls.size() == 3);
  auto orch = test::ScriptedModel::request_text(rig.model.calls[0].req);
  CHECK(base::contains(orch, "--- blocks the code index finds for the words of the ticket"));
  CHECK(base::contains(orch, "game.player"));
  CHECK(base::contains(orch, "src/game/player.cpp"));
  // Each worker's files were compiled; the project's full build ran once, after the last block.
  CHECK(rig.tests.compile_calls == std::vector<std::vector<std::string>>{{"src/game/world.cpp"}, {"src/game/player.cpp"}});
  CHECK(rig.tests.calls.size() == 1);
  CHECK(rig.tests.all_calls.size() == 1);  // and every test: nothing else checks this project before the ticket closes (ADR 0100)
  CHECK(base::contains(t, "compile check ok; the full build and tests run after the last block"));
}

TEST_CASE("imported ticket: a full build failing in a block's file goes back to that block's worker") {
  LegacyRig rig;
  int builds = 0;
  rig.tests.fn = [&](const std::vector<std::string>&) {
    std::string summary = "src/game/world.cpp:9:3: error: 'mud_' was not declared in this scope";
    if (++builds == 1) return build::TestRun{false, false, summary, {}, "build failed\n" + summary + "\n"};
    return build::TestRun{true, true, "", {}, "build ok; tests ok\n"};
  };
  rig.plan_world_then_player();
  rig.worker_done("tiles slow the player down");
  rig.worker_done("the player walks at the tile's speed");
  rig.worker_done("declared the mud factor");  // the world's worker again, with the build errors
  auto r = rig.engine->task("Make the player walk slower on mud tiles of the world");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto t = rig.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK(base::contains(t, "the full build fails in a file of game.world"));
  REQUIRE(rig.model.calls.size() == 4);
  auto again = test::ScriptedModel::request_text(rig.model.calls[3].req);
  CHECK(base::contains(again, "The project's full build fails after the changes of this ticket"));
  CHECK(base::contains(again, "'mud_' was not declared"));
  CHECK(builds == 2);
}

TEST_CASE("imported context: a task that names functions gets the linked declarations their bodies use (ADR 0029)") {
  Legacy p;
  test::write(p / "src/game/player.cpp",
              "#include \"hpp/player.hpp\"\n\n#include \"hpp/world.hpp\"\n\n"
              "void Player::Update(float dt, const World& world) {\n    Vec2 next{pos_.x + dt, pos_.y};\n"
              "    if (world.IsWalkable(next)) pos_ = next;\n}\n\n"
              "Vec2 Player::Position() const {\n    static World shown;\n    shown.Draw();\n    return pos_;\n}\n");
  std::string world = "#pragma once\n\nclass World {\npublic:\n    void Update(float dt);\n    bool IsWalkable(Vec2 p) const;\n"
                      "    void Draw() const;\n";
  for (int i = 0; i < 80; ++i) world += "    int Unused" + std::to_string(i) + "(int a, int b) const;\n";
  world += "};\n";
  test::write(p / "src/game/hpp/world.hpp", world);
  test::ScriptedModel model;
  test::FakeTests tests;
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), test::test_config(), o);
  REQUIRE(e);
  // The task names update(): only what Player::Update uses comes from world.hpp.
  auto focused = (*e)->context_for(agents::Role::Worker, "game.player", "the player must not walk into water in update");
  CHECK(base::contains(focused, "the declarations that Update of this task use"));
  CHECK(base::contains(focused, "bool IsWalkable(Vec2 p) const;"));
  CHECK_FALSE(base::contains(focused, "void Draw() const;"));
  // No function named: the declarations the whole block uses, as before.
  auto whole = (*e)->context_for(agents::Role::Worker, "game.player", "make it nicer");
  CHECK(base::contains(whole, "the declarations this block uses"));
  CHECK(base::contains(whole, "bool IsWalkable(Vec2 p) const;"));
  CHECK(base::contains(whole, "void Draw() const;"));
}

TEST_CASE("imported ticket: a project test of no block that checks the old behaviour goes to the tester, not up the tiers (bugs.txt 26)") {
  // T-0003 of ~/.config/hypr: the change was right, an old test of the project (a file of no card) expected the
  // old number; the worker ran again on cheap, then on medium, and could not touch the test.
  Legacy p;
  p.card("game.scripts", "purpose scripts\nkind leaf\nthread main\nfiles scripts/start.sh\n");
  test::write(p / "scripts/start.sh", "#!/bin/bash\necho 1\n");
  test::write(p / "tests/behaviour/start_test.sh", "#!/bin/bash\n[ \"$(scripts/start.sh)\" = 1 ]\n");
  test::ScriptedModel model;
  test::FakeTests tests;
  int runs = 0;
  tests.fn = [&](const std::vector<std::string>&) {
    if (++runs == 1) return build::TestRun{true, false, "", {}, "build ok\nFAIL tests/behaviour/start_test.sh\n"};
    return build::TestRun{true, true, "", {}, "build ok; tests ok\n"};
  };
  auto cfg = test::test_config();
  cfg.test_dir = "tests/behaviour";
  cfg.test_command = "true";
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  model.tool("dispatch", {{"block", "game.scripts"}, {"difficulty", "S"}, {"why", "start at 2"}});
  model.tool("write_file", {{"path", "scripts/start.sh"}, {"content", "#!/bin/bash\necho 2\n"}});
  model.tool("report", {{"status", "done"}, {"fix", "the script starts at 2"}, {"files", "scripts/start.sh"}, {"api", "unchanged"}});
  model.tool("write_file", {{"path", "tests/behaviour/start_test.sh"}, {"content", "#!/bin/bash\n[ \"$(scripts/start.sh)\" = 2 ]\n"}});
  model.tool("report", {{"status", "done"}, {"fix", "the test expects 2, as the ticket asks"}, {"files", "tests/behaviour/start_test.sh"}});
  // The behaviour test of the feature, as always at its end.
  model.tool("write_file", {{"path", "tests/behaviour/start_twice_test.sh"}, {"content", "#!/bin/bash\n[ \"$(scripts/start.sh)\" = 2 ]\n"}});
  model.tool("report", {{"status", "done"}, {"files", "tests/behaviour/start_twice_test.sh"}, {"fix", "starts at 2"}});
  model.tool("close", {{"verdict", "done"}});
  auto r = (*e)->task("The script starts at 2");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(model.calls.size() == 8);  // one worker run, no second one on a stronger tier
  auto tester = test::ScriptedModel::request_text(model.calls[3].req);
  CHECK_MESSAGE(base::contains(tester, "After it the project's tests tests/behaviour/start_test.sh fail"), tester);
  CHECK(base::contains(tester, "the script starts at 2"));
  CHECK(base::contains(test::read(p / "tests/behaviour/start_test.sh"), "= 2 ]"));
  auto t = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_FALSE(base::contains(t, "escalating"));
}

TEST_CASE("imported ticket: a worker's retry sees its block's files as the last attempt left them (bugs.txt 27)") {
  Legacy p;
  p.card("game.scripts", "purpose scripts\nkind leaf\nthread main\nfiles scripts/start.sh\n");
  test::write(p / "scripts/start.sh", "#!/bin/bash\necho one\n");
  test::ScriptedModel model;
  test::FakeTests tests;
  int runs = 0;
  tests.fn = [&](const std::vector<std::string>&) {
    if (++runs == 1) return build::TestRun{true, false, "", {}, "build ok\nthe start is wrong\n"};
    return build::TestRun{true, true, "", {}, "build ok; tests ok\n"};
  };
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), test::test_config(), o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  model.tool("dispatch", {{"block", "game.scripts"}, {"difficulty", "S"}, {"why", "start at two"}});
  model.tool("write_file", {{"path", "scripts/start.sh"}, {"content", "#!/bin/bash\necho two\n"}});
  model.tool("report", {{"status", "done"}, {"fix", "starts at two"}, {"files", "scripts/start.sh"}, {"api", "unchanged"}});
  model.tool("report", {{"status", "done"}, {"fix", "starts at two, checked"}, {"files", "scripts/start.sh"}, {"api", "unchanged"}});
  model.tool("close", {{"verdict", "done"}});
  auto r = (*e)->task("The script starts at two");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(model.calls.size() == 5);
  auto first = test::ScriptedModel::request_text(model.calls[1].req);
  auto retry = test::ScriptedModel::request_text(model.calls[3].req);
  CHECK(base::contains(first, "echo one"));
  CHECK_MESSAGE(base::contains(retry, "echo two"), retry);
  CHECK_FALSE(base::contains(retry, "echo one"));
}

TEST_CASE("imported ticket: with [test] dir, guide and command a feature ends with a behaviour test in the project's framework") {
  BehaviourRig rig;
  rig.script_until_the_test();
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("Make the player walk slower on mud");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 5);
  auto tester = test::ScriptedModel::request_text(rig.model.calls[2].req);
  CHECK(base::contains(tester, "TESTER of a feature of an imported project"));
  CHECK(base::contains(tester, "the project's test folder: tests/behaviour"));
  CHECK(base::contains(tester, "an existing test: tests/behaviour/walk_test.txt"));
  CHECK(base::contains(tester, "A test is a text file with lines `given`"));
  CHECK(base::contains(tester, "the player walks at half speed on mud"));  // what the worker did
  CHECK(test::read(rig.p / "tests/behaviour/mud_test.txt") == "given a player on mud\ndo walk 1 s\nexpect x == 0.5\n");
  auto t = rig.ticket();
  CHECK(base::contains(t, "behaviour test tests/behaviour/mud_test.txt passes: half speed on mud"));
  CHECK_FALSE(std::filesystem::exists(rig.p / ".karkas/cache/ticket_tests.txt"));  // the list goes with the ticket
}

TEST_CASE("imported ticket: a behaviour test that fails on a building project goes back to the orchestrator with its output") {
  BehaviourRig rig;
  int runs = 0;
  rig.tests.fn = [&](const std::vector<std::string>&) {
    if (++runs == 1) return build::TestRun{true, true, "", {}, "build ok; tests ok\n"};
    return build::TestRun{true, false, "", {}, "build ok; mud_test: expected x == 0.5, got x == 1\n"};
  };
  rig.script_until_the_test();
  rig.model.tool("escalate", {{"note", "later"}});
  auto r = rig.engine->task("Make the player walk slower on mud");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 5);
  auto back = test::ScriptedModel::request_text(rig.model.calls[4].req);
  CHECK(base::contains(back, "The behaviour test tests/behaviour/mud_test.txt written for this ticket fails"));
  CHECK(base::contains(back, "expected x == 0.5, got x == 1"));
  CHECK(base::contains(rig.ticket(), "the behaviour test tests/behaviour/mud_test.txt fails: back to the orchestrator"));
}

TEST_CASE("imported ticket: after a failing behaviour test a block done in the run is sent once more, with the test's output") {
  BehaviourRig rig;
  int runs = 0;
  rig.tests.fn = [&](const std::vector<std::string>&) {
    ++runs;
    if (runs == 2) return build::TestRun{true, false, "", {}, "build ok; mud_test: expected x == 0.5, got x == 1\n"};
    return build::TestRun{true, true, "", {}, "build ok; tests ok\n"};
  };
  rig.script_until_the_test();
  rig.model.tool("dispatch", {{"block", "game.player"}, {"difficulty", "S"}, {"why", "the speed on mud is not applied"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "apply the mud factor in Update"}, {"files", json::array()}, {"api", "unchanged"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("Make the player walk slower on mud");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 7);
  // The orchestrator was not told that game.player answered already: it may send it again.
  auto back = test::ScriptedModel::request_text(rig.model.calls[4].req);
  CHECK(base::contains(back, "a block done in this run may get it once more"));
  CHECK_FALSE(base::contains(back, "- game.player: done"));
  // After the fix passed, the orchestrator hears it, and nothing says the test still fails.
  auto closing = test::ScriptedModel::request_text(rig.model.calls[6].req);
  CHECK(base::contains(closing, "The behaviour test passes now, after the fix of game.player."));
  CHECK_FALSE(base::contains(closing, "still fails"));
  auto again = test::ScriptedModel::request_text(rig.model.calls[5].req);
  CHECK(rig.model.calls[5].tier == "medium");  // a fix of a failing behaviour test goes a tier up
  CHECK(base::contains(again, "The behaviour test tests/behaviour/mud_test.txt of this ticket fails after the blocks were done"));
  CHECK(base::contains(again, "expected x == 0.5, got x == 1"));
  CHECK_MESSAGE(base::contains(rig.ticket(), "status  closed"), rig.ticket());
}

TEST_CASE("imported ticket: a fix of a behaviour test that answers not_here goes to the orchestrator, and the next send is strong") {
  BehaviourRig rig;
  int runs = 0;
  rig.tests.fn = [&](const std::vector<std::string>&) {
    ++runs;
    if (runs == 2) return build::TestRun{true, false, "", {}, "build ok; mud_test: expected x == 0.5, got x == 1\n"};
    return build::TestRun{true, true, "", {}, "build ok; tests ok\n"};
  };
  rig.script_until_the_test();
  rig.model.tool("dispatch", {{"block", "game.player"}, {"difficulty", "S"}, {"why", "the speed on mud is not applied"}});
  rig.model.tool("report", {{"status", "not_here"}, {"cause", "Update looks right to me"}});
  rig.model.tool("dispatch", {{"block", "game.player"}, {"difficulty", "S"}, {"why", "Update never reads the tile: multiply dt by tile.speed"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "Update multiplies dt by the tile's speed"}, {"files", json::array()}, {"api", "unchanged"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("Make the player walk slower on mud");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 9);
  CHECK(rig.model.calls[5].tier == "medium");
  auto orch = test::ScriptedModel::request_text(rig.model.calls[6].req);  // straight back, no navigator in between
  CHECK(base::contains(orch, "The behaviour test still fails: 1 more send(s)"));
  CHECK(rig.model.calls[7].tier == "strong");
  CHECK(base::contains(test::ScriptedModel::request_text(rig.model.calls[7].req), "multiply dt by tile.speed"));
  auto t = rig.ticket();
  CHECK(base::contains(t, "game.player could not fix the behaviour test"));
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
}

TEST_CASE("imported ticket: a fix worker that finds the flaw in the behaviour test sends it to the behaviour tester") {
  BehaviourRig rig;
  int runs = 0;
  rig.tests.fn = [&](const std::vector<std::string>&) {
    ++runs;
    if (runs == 2) return build::TestRun{true, false, "", {}, "build ok; mud_test: expected x == 0.5, got x == 0.6\n"};
    return build::TestRun{true, true, "", {}, "build ok; tests ok\n"};
  };
  rig.script_until_the_test();
  rig.model.tool("dispatch", {{"block", "game.player"}, {"difficulty", "S"}, {"why", "the speed on mud is not applied"}});
  rig.model.tool("report", {{"status", "needs_tester"}, {"cause", "the mud starts at x = 0.2: the player walks 0.2 s on grass first"},
                            {"fix", "expect x == 0.6"}});
  rig.model.tool("write_file", {{"path", "tests/behaviour/mud_test.txt"}, {"content", "given a player on mud\ndo walk 1 s\nexpect x == 0.6\n"}});
  rig.model.tool("report", {{"status", "done"}, {"files", "tests/behaviour/mud_test.txt"}, {"fix", "the walk starts on grass: expect 0.6"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("Make the player walk slower on mud");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 9);
  // Not the contract tester (an imported project has none): the behaviour tester, with the worker's finding.
  auto fix = test::ScriptedModel::request_text(rig.model.calls[6].req);
  CHECK(base::contains(fix, "found that the behaviour test of this ticket is wrong, not the code"));
  CHECK(base::contains(fix, "the mud starts at x = 0.2"));
  CHECK(base::contains(fix, "The test: tests/behaviour/mud_test.txt"));
  CHECK_FALSE(base::contains(fix, "tests/contract"));
  auto closing = test::ScriptedModel::request_text(rig.model.calls[8].req);
  CHECK(base::contains(closing, "The behaviour test passes now: game.player found a flaw in it and the tester corrected it"));
  CHECK_FALSE(base::contains(closing, "still fails"));
  auto t = rig.ticket();
  CHECK(base::contains(t, "the tester corrected the behaviour test (game.player found the flaw); it passes"));
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
}

TEST_CASE("imported ticket: a behaviour test the tester cannot correct leaves the orchestrator to decide by the facts") {
  BehaviourRig rig;
  int runs = 0;
  rig.tests.fn = [&](const std::vector<std::string>&) {
    ++runs;
    if (runs >= 2) return build::TestRun{true, false, "", {}, "build ok; mud_test: expected x == 0.5, got x == 0.6\n"};
    return build::TestRun{true, true, "", {}, "build ok; tests ok\n"};
  };
  rig.script_until_the_test();
  rig.model.tool("dispatch", {{"block", "game.player"}, {"difficulty", "S"}, {"why", "the speed on mud is not applied"}});
  rig.model.tool("report", {{"status", "needs_tester"}, {"cause", "the mud starts at x = 0.2"}});
  rig.model.tool("report", {{"status", "failed"}, {"cause", "I cannot place the player on mud"}});
  rig.model.tool("escalate", {{"note", "a human checks the test"}});
  auto r = rig.engine->task("Make the player walk slower on mud");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 8);
  auto orch = test::ScriptedModel::request_text(rig.model.calls[7].req);
  CHECK(base::contains(orch, "The behaviour test is in doubt: game.player found a flaw in it"));
  CHECK(base::contains(orch, "Close with verdict done when the facts show the request is in place"));
  CHECK_FALSE(base::contains(orch, "still fails"));
  CHECK(base::contains(rig.ticket(), "the tester could not correct the behaviour test: back to the orchestrator"));
}

TEST_CASE("imported ticket: a new source file of a block reaches the project's build by Karkas (ADR 0030)") {
  LegacyRig rig;
  rig.p.card("game.player", "purpose the player\nkind leaf\nthread main\nfiles src/game/player.cpp src/game/hpp/player.hpp\n"
                            "files src/game/hud.cpp\nfn update(float, World) -> void\nfn position() -> Vec2\nfn bag() -> Inventory\n"
                            "call game.world:is_walkable\nuse game.inventory\nuse util.math\n");
  test::write(rig.p / "src/game/hud.cpp", "// the player's hud\n");
  rig.plan_world_then_player();
  rig.worker_done("tiles slow the player down");
  rig.worker_done("the player shows a hud");
  auto r = rig.engine->task("Make the player walk slower on mud tiles of the world");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto cmake = test::read(rig.p / "CMakeLists.txt");
  CHECK_MESSAGE(base::contains(cmake, "src/game/hud.cpp src/game/main.cpp"), cmake);
  auto t = rig.ticket();
  CHECK(base::contains(t, "Karkas added the new file(s) of game.player to the project's build: CMakeLists.txt: src/game/hud.cpp"));
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
}

TEST_CASE("imported ticket: a linker error goes to the block of its symbol (ADR 0030)") {
  LegacyRig rig;
  int builds = 0;
  rig.tests.fn = [&](const std::vector<std::string>&) {
    std::string summary = "/usr/bin/ld: <artificial>:(.text+0x1f): undefined reference to `World::IsWalkable(Vec2)'\n"
                          "collect2: error: ld returned 1 exit status";
    if (++builds == 1) return build::TestRun{false, false, summary, {}, "build failed\n" + summary + "\n"};
    return build::TestRun{true, true, "", {}, "build ok; tests ok\n"};
  };
  rig.plan_world_then_player();
  rig.worker_done("tiles slow the player down");
  rig.worker_done("the player walks at the tile's speed");
  rig.worker_done("defined World::IsWalkable");
  auto r = rig.engine->task("Make the player walk slower on mud tiles of the world");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto t = rig.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK(base::contains(t, "the full build fails in a file of game.world"));
  REQUIRE(rig.model.calls.size() == 4);
  CHECK(base::contains(test::ScriptedModel::request_text(rig.model.calls[3].req), "undefined reference to `World::IsWalkable"));
}

TEST_CASE("imported ticket: a full build no error of which names a block goes to the orchestrator, not the human (ADR 0030)") {
  LegacyRig rig;
  int builds = 0;
  rig.tests.fn = [&](const std::vector<std::string>&) {
    std::string summary = "/usr/bin/ld: cannot find -lgamepad\ncollect2: error: ld returned 1 exit status";
    if (++builds == 1) return build::TestRun{false, false, summary, {}, "build failed\n" + summary + "\n"};
    return build::TestRun{true, true, "", {}, "build ok; tests ok\n"};
  };
  rig.plan_world_then_player();
  rig.worker_done("tiles slow the player down");
  rig.worker_done("the player reads the gamepad");
  rig.model.tool("dispatch", {{"block", "game.player"}, {"difficulty", "S"}, {"why", "drop the gamepad library the build cannot find"}});
  rig.worker_done("the player reads the keyboard again");
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("Make the player walk slower on mud tiles of the world");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto t = rig.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK(base::contains(t, "the full build fails and no error names a block's file: back to the orchestrator"));
  REQUIRE(rig.model.calls.size() >= 5);
  auto orch = test::ScriptedModel::request_text(rig.model.calls[3].req);
  CHECK(base::contains(orch, "no error names a file of a block"));
  CHECK(base::contains(orch, "cannot find -lgamepad"));
  CHECK_FALSE(base::contains(orch, "Already answered in this run (do not send them the ticket again):\n- game.player"));
  auto again = test::ScriptedModel::request_text(rig.model.calls[4].req);
  CHECK(base::contains(again, "The project's full build fails after the changes of this ticket"));
  CHECK(builds == 2);
}

TEST_CASE("imported ticket: a fix worker's not_here that names the behaviour test goes to the behaviour tester (ADR 0030)") {
  BehaviourRig rig;
  int runs = 0;
  rig.tests.fn = [&](const std::vector<std::string>&) {
    ++runs;
    if (runs == 2) return build::TestRun{true, false, "", {}, "build ok; mud_test: expected x == 0.5, got x == 0.6\n"};
    return build::TestRun{true, true, "", {}, "build ok; tests ok\n"};
  };
  rig.script_until_the_test();
  rig.model.tool("dispatch", {{"block", "game.player"}, {"difficulty", "S"}, {"why", "the speed on mud is not applied"}});
  rig.model.tool("report", {{"status", "not_here"},
                            {"cause", "the code is right; tests/behaviour/mud_test.txt starts the walk on grass, so x is 0.6"}});
  rig.model.tool("write_file", {{"path", "tests/behaviour/mud_test.txt"}, {"content", "given a player on mud\ndo walk 1 s\nexpect x == 0.6\n"}});
  rig.model.tool("report", {{"status", "done"}, {"files", "tests/behaviour/mud_test.txt"}, {"fix", "the walk starts on grass: expect 0.6"}});
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("Make the player walk slower on mud");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(rig.model.calls.size() == 9);
  auto fix = test::ScriptedModel::request_text(rig.model.calls[6].req);
  CHECK(base::contains(fix, "found that the behaviour test of this ticket is wrong, not the code"));
  CHECK(base::contains(fix, "starts the walk on grass"));
  auto t = rig.ticket();
  CHECK(base::contains(t, "game.player blames the behaviour test tests/behaviour/mud_test.txt (not_here): it goes to the behaviour tester"));
  CHECK(base::contains(t, "the tester corrected the behaviour test (game.player found the flaw); it passes"));
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
}

TEST_CASE("imported ticket: a block of the plan that answers not_here goes back to the orchestrator, not up the tree (ADR 0031)") {
  LegacyRig rig;
  rig.plan_world_then_player();
  rig.model.tool("report", {{"status", "needs_info"}, {"cause", "the walkable tiles need a speed the player does not give"}});
  rig.model.tool("dispatch", {{"block", "game.player"}, {"difficulty", "S"}, {"why", "the player gives the tile speed"}});
  rig.worker_done("the player gives the tile speed");
  rig.model.tool("close", {{"verdict", "done"}});
  auto r = rig.engine->task("Make the player walk slower on mud tiles of the world");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto t = rig.ticket();
  CHECK(base::contains(t, "game.world of the plan answered needs_info: back to the orchestrator"));
  REQUIRE(rig.model.calls.size() >= 3);
  auto orch = test::ScriptedModel::request_text(rig.model.calls[2].req);
  CHECK_MESSAGE(base::contains(orch, "game.world: needs_info: the walkable tiles need a speed"), orch);
  CHECK(base::contains(orch, "Planned and not sent yet: game.player"));
  CHECK_FALSE(base::contains(t, "navigator"));
}

TEST_CASE("imported ticket: a worker's done with no file of its block changed is no part done (ADR 0031)") {
  Legacy p;
  test::ScriptedModel model;
  test::FakeTests tests;
  auto cfg = test::test_config();
  cfg.done_needs_change = true;
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  model.tool("dispatch", {{"block", "game.world"}, {"difficulty", "S"}, {"why", "walkable tiles"},
                          {"next", json::array({{{"block", "game.player"}, {"difficulty", "S"}, {"why", "the player's speed"}}})}});
  // The world's worker restates the plan and changes nothing.
  model.tool("report", {{"status", "done"}, {"fix", "the tiles belong to game.player"}, {"files", json::array()}, {"api", "unchanged"}});
  model.tool("dispatch", {{"block", "game.player"}, {"difficulty", "S"}, {"why", "the player walks at the tile's speed"}});
  // The player's worker writes its file.
  model.tool("write_file", {{"path", "src/game/player.cpp"}, {"content", "// the player walks at the tile's speed\n"}});
  model.tool("report", {{"status", "done"}, {"fix", "the player walks at the tile's speed"}, {"files", "src/game/player.cpp"},
                        {"api", "unchanged"}});
  model.tool("close", {{"verdict", "done"}});
  auto r = (*e)->task("Make the player walk slower on mud tiles of the world");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  auto t = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK(base::contains(t, "game.world reported done but changed no file of its block: back to the orchestrator"));
  auto orch = test::ScriptedModel::request_text(model.calls[2].req);
  CHECK_MESSAGE(base::contains(orch, "game.world: reported done without changing a file: the tiles belong to game.player"), orch);
  // The player's part counts: its file changed.
  CHECK(base::contains(t, "fix     game.player: the player walks at the tile's speed"));
  CHECK_FALSE(base::contains(t, "fix     game.world:"));
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
}

TEST_CASE("imported ticket: an unowned test named only by filename or reported via needs_tester goes to the behaviour tester (bugs.txt 26, T-0006)") {
  Legacy p;
  p.card("game.scripts", "purpose scripts\nkind leaf\nthread main\nfiles scripts/start.sh\n");
  test::write(p / "scripts/start.sh", "#!/bin/bash\necho old_line\n");
  test::write(p / "tests/behaviour/start_test.sh", "#!/bin/bash\ngrep -q old_line scripts/start.sh\n");
  test::ScriptedModel model;
  test::FakeTests tests;
  int runs = 0;
  tests.fn = [&](const std::vector<std::string>&) {
    // Runner prints only the bare filename "start_test.sh", without "tests/behaviour/".
    if (++runs == 1) return build::TestRun{true, false, "", {}, "build ok\nFAIL: start_test.sh (expected old_line)\n"};
    return build::TestRun{true, true, "", {}, "build ok; tests ok\n"};
  };
  auto cfg = test::test_config();
  cfg.test_dir = "tests/behaviour";
  cfg.test_command = "true";
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), cfg, o);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));

  model.tool("dispatch", {{"block", "game.scripts"}, {"difficulty", "S"}, {"why", "print new_line"}});
  model.tool("write_file", {{"path", "scripts/start.sh"}, {"content", "#!/bin/bash\necho new_line\n"}});
  // Worker runs test() inside its run, sees start_test.sh fail + hint, and reports needs_tester.
  model.tool("test", json::object());
  model.tool("report", {{"status", "needs_tester"}, {"cause", "start_test.sh greps exact old_line"}, {"fix", "check output new_line"}});
  // Behaviour tester updates start_test.sh (instead of failing with kImportedNoTester).
  model.tool("write_file", {{"path", "tests/behaviour/start_test.sh"}, {"content", "#!/bin/bash\n[ \"$(scripts/start.sh)\" = new_line ]\n"}});
  model.tool("report", {{"status", "done"}, {"files", "tests/behaviour/start_test.sh"}, {"fix", "checks script output new_line"}});
  // End-of-feature behaviour test.
  model.tool("write_file", {{"path", "tests/behaviour/new_line_test.sh"}, {"content", "#!/bin/bash\n[ \"$(scripts/start.sh)\" = new_line ]\n"}});
  model.tool("report", {{"status", "done"}, {"files", "tests/behaviour/new_line_test.sh"}, {"fix", "new_line works"}});
  model.tool("close", {{"verdict", "done"}});

  auto r = (*e)->task("Make start.sh print new_line");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  // Verify the worker received the hint on test() failure.
  auto after_test = test::ScriptedModel::request_text(model.calls[3].req);
  CHECK(base::contains(after_test, "project tests outside your block's files cannot be edited by a worker"));
  CHECK(base::contains(test::read(p / "tests/behaviour/start_test.sh"), "new_line"));
  auto t = test::read(p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK(base::contains(t, "the tester updated the project's test(s) after game.scripts reported needs_tester"));
}

namespace {

// Blocks of Karkas' own beside the imported ones, whose build stops for the errors of whoever has some (bugs.txt 34).
struct BesideRig : LegacyRig {
  BesideRig() {
    for (const std::string b : {"quests", "house"}) {
      p.card(b, "purpose the " + b + " of the game\nkind leaf\nthread main\nfn enter() -> int\n");
      test::write(p / ("blocks/" + b + "/api/" + b + ".hpp"), "#pragma once\nnamespace " + b + " {\nint enter();\n}\n");
      test::write(p / ("blocks/" + b + "/impl/" + b + ".cpp"), "#include \"" + b + ".hpp\"\nnamespace " + b + " {\nint enter() { return 1; }\n}\n");
    }
  }
  static build::TestRun fails(const std::vector<std::string>& blocks) {
    std::string summary;
    for (const auto& b : blocks) summary += (summary.empty() ? "" : "\n") + ("blocks/" + b + "/impl/" + b + ".cpp:3:9: error: 'Cat' has no member named 'restart'");
    build::TestRun r{false, false, summary, {}, "build failed\n" + summary + "\n"};
    r.broken = blocks;
    return r;
  }
  void plan(const std::string& first, const std::string& then) {
    model.tool("dispatch", {{"block", first}, {"difficulty", "S"}, {"why", "its rooms"}, {"next", json::array({{{"block", then}, {"difficulty", "S"}, {"why", "its quests"}}})}});
  }
  [[nodiscard]] std::vector<std::string> tiers() const {
    std::vector<std::string> out;
    for (const auto& c : model.calls) out.push_back(c.tier);
    return out;
  }
};

const build::TestRun kGood{true, true, "", {}, "build ok; tests ok\n"};

}  // namespace

TEST_CASE("imported ticket: errors of another block are no failure of the worker, nor a reason for a stronger model (bugs.txt 34)") {
  // T-0008 to T-0014 of a birthday game: four new blocks did not compile, and every worker of one failed for the three others.
  BesideRig rig;
  bool repaired = false;
  rig.tests.fn = [&](const std::vector<std::string>&) { return repaired ? kGood : BesideRig::fails({"quests"}); };
  rig.plan("house", "quests");
  rig.worker_done("the house has rooms");
  rig.model.then([&](const models::Request&) {
    repaired = true;
    return test::tool_response("report", {{"status", "done"}, {"fix", "the quests restart the cat"}, {"files", json::array()}, {"api", "unchanged"}});
  });
  const auto r = rig.engine->task("The player enters the house and gets quests");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto t = rig.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(rig.model.calls.size() == 3, t);  // the orchestrator, and each worker once
  CHECK(base::contains(t, "house compiles; the project does not build yet for the errors of quests"));
}

TEST_CASE("imported ticket: a block written beside the imported code gets into the program by Karkas (ADR 0121, bugs.txt 43)") {
  BesideRig rig;
  rig.p.card("quests", "purpose the quests of the game\nkind leaf\nthread main\nfn enter() -> int\ncall house:enter\n");
  rig.tests.fn = [&](const std::vector<std::string>&) { return kGood; };
  rig.model.tool("dispatch", {{"block", "quests"}, {"difficulty", "S"}, {"why", "its quests"}});
  rig.worker_done("the quests begin in the house");
  const auto r = rig.engine->task("The player gets quests in the house");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto t = rig.ticket();
  CHECK_MESSAGE(base::contains(t, "Karkas added the new file(s) of quests to the project's build: CMakeLists.txt: blocks/quests/impl/quests.cpp"), t);
  const auto cmake = test::read(rig.p / "CMakeLists.txt");
  CHECK_MESSAGE(base::contains(cmake, "target_sources(game PRIVATE\n    blocks/house/impl/house.cpp\n    blocks/quests/impl/quests.cpp\n)"), cmake);
  CHECK_MESSAGE(base::contains(cmake, "target_include_directories(game PRIVATE\n    blocks/house/api\n    blocks/quests/api\n)"), cmake);
}

TEST_CASE("imported ticket: after the last block every block whose file has an error gets its errors, one after another (bugs.txt 34)") {
  BesideRig rig;
  std::vector<std::string> broken = {"house", "quests"};
  rig.tests.fn = [&](const std::vector<std::string>&) { return broken.empty() ? kGood : BesideRig::fails(broken); };
  const auto repairs = [&](const std::string& block) {
    rig.model.then([&broken, block](const models::Request&) {
      std::erase(broken, block);
      return test::tool_response("report", {{"status", "done"}, {"fix", block + " calls the cat as it is"}, {"files", json::array()}, {"api", "unchanged"}});
    });
  };
  rig.model.tool("dispatch", {{"block", "game.world"}, {"difficulty", "S"}, {"why", "a door on the island"}});
  rig.worker_done("the island has a door");
  repairs("house");
  repairs("quests");
  rig.model.tool("close", {{"verdict", "done"}});
  const auto r = rig.engine->task("The island has a door to the house");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto t = rig.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK(base::contains(t, "the full build fails in a file of house: its worker gets the errors"));
  CHECK(base::contains(t, "the full build fails in a file of quests: its worker gets the errors"));
}

TEST_CASE("imported ticket: a block that cannot repair its errors gets them twice, and none outside of the human's limit gets any (bugs.txt 34)") {
  BesideRig rig;
  SUBCASE("twice at most") {
    // Its files compile by themselves and the build stops in them all the same: only the ticket sees that.
    rig.tests.fn = [&](const std::vector<std::string>&) {
      const std::string summary = "src/game/world.cpp:9:3: error: 'mud_' was not declared in this scope";
      build::TestRun r{false, false, summary, {}, "build failed\n" + summary + "\n"};
      r.broken = {"game.world"};
      return r;
    };
    rig.model.tool("dispatch", {{"block", "game.world"}, {"difficulty", "S"}, {"why", "a door on the island"}});
    for (int i = 0; i < 8; ++i) rig.worker_done("done, as I see it");
    const auto r = rig.engine->task("The island has a door to the house");
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    const auto t = rig.ticket();
    CHECK_FALSE_MESSAGE(base::contains(t, "status  closed"), t);
    int sent = 0;
    for (auto at = t.find("its worker gets the errors"); at != std::string::npos; at = t.find("its worker gets the errors", at + 1)) ++sent;
    CHECK_MESSAGE(sent == 2, t);
    CHECK_MESSAGE(base::contains(t, "status  escalated"), t);
  }
  SUBCASE("inside the limit only") {
    rig.tests.fn = [&](const std::vector<std::string>&) { return BesideRig::fails({"quests"}); };
    rig.worker_done("the house has rooms");
    const auto r = rig.engine->task("The house has rooms", "house");
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    const auto t = rig.ticket();
    CHECK_FALSE_MESSAGE(base::contains(t, "its worker gets the errors"), t);
    CHECK_MESSAGE(base::contains(t, "status  escalated"), t);
    CHECK_MESSAGE(rig.model.calls.size() == 1, t);  // its worker did its part: nobody tried it again on a stronger model
  }
}
