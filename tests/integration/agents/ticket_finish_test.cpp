// A ticket ends by itself (docs/adr/0085): the project is checked before the first agent and before closing, a broken
// build goes to one agent for all blocks, and what was broken before the ticket ends no plan.
#include <doctest/doctest.h>

#include <nlohmann/json.hpp>

#include "kk/agents/engine.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/build/runner.hpp"
#include "kk/build/testing.hpp"
#include "kk/models/types.hpp"
#include "kk/project/state.hpp"
#include "kk/test/support.hpp"
#include "kk/test/project_setup.hpp"

using namespace kk;
using json = nlohmann::json;
using namespace kk::test;

namespace {

// A small game: app opens the window and reads the input, player moves through physics.
struct Game : Setup {
  Game() {
    test::write(d / "project.ksl", "@project game\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\nidea    a platformer\n");
    block("physics", "kind leaf\nthread main\nfn move(x: int) -> int\n", "int move(int x);", "int move(int x) { return x + 1; }");
    block("input", "kind leaf\nthread main\nfn poll() -> int\n", "int poll();", "int poll() { return 1; }");
    block("window", "kind leaf\nthread main\nfn launch() -> bool\n", "bool launch();", "bool launch() { return true; }");
    block("player", "kind leaf\nthread main\ncall physics:move\nfn step() -> int\n", "int step();", "int step() { return physics::move(1); }", "physics");
    card("app", "kind entry\nthread main\ncall window:launch\ncall input:poll\ncall player:step\n");
    test::write(d / "blocks/app/impl/main.cpp",
                "#include \"input.hpp\"\n#include \"player.hpp\"\n#include \"window.hpp\"\nint main() {\n  if (!window::launch()) return 1;\n"
                "  return input::poll() + player::step() > 100 ? 1 : 0;\n}\n");
  }
  void block(const std::string& id, const std::string& lines, const std::string& api, const std::string& impl, const std::string& uses = "") {
    card(id, lines);
    test::write(d / ("blocks/" + id + "/api/" + id + ".hpp"), "#pragma once\nnamespace " + id + " {\n" + api + "\n}\n");
    test::write(d / ("blocks/" + id + "/impl/" + id + ".cpp"),
                "#include \"" + id + ".hpp\"\n" + (uses.empty() ? "" : "#include \"" + uses + ".hpp\"\n") + "namespace " + id + " {\n" + impl + "\n}\n");
  }
};

build::TestRun broken(const std::vector<std::string>& blocks) {
  build::TestRun r;
  r.broken = blocks;
  for (const auto& b : blocks) r.errors.push_back("blocks/" + b + "/impl/" + b + ".cpp:3:1: error: no such thing in " + b);
  r.build_summary = base::join(r.errors, "\n");
  r.text = "build failed\n" + r.build_summary + "\n";
  return r;
}

build::TestRun failing(const std::string& block, const std::string& what) {
  build::TestRun r;
  r.build_ok = true;
  build::BlockTests t;
  t.block = block;
  t.failures = {what};
  r.blocks = {t};
  r.text = "tests " + block + "\nfail " + what + "\n";
  return r;
}

// The project's own tests: Karkas knows no blocks in them.
build::TestRun own_tests(const std::string& verdict) {
  build::TestRun r;
  r.build_ok = true;
  r.text = "build ok; tests (ctest): " + verdict + "\n";
  return r;
}

// They were ended before their end: nobody knows what they would have said.
build::TestRun hanging() {
  auto r = own_tests("NOT FINISHED: it wrote nothing for 600 s\nthe player waits for a wall");
  r.cut = "it wrote nothing for 600 s";
  return r;
}

}  // namespace

TEST_CASE("finish: a ticket that asks for the build gets one agent for all broken blocks and no orchestrator") {
  Game g;
  g.tests.check_fn = states({broken({"physics", "window"}), whole()});
  g.model.tool("write_file", {{"path", "blocks/physics/impl/physics.cpp"}, {"content", "#include \"physics.hpp\"\nint physics::move(int x) { return x; }\n"}});
  g.model.tool("write_file", {{"path", "blocks/window/impl/window.cpp"}, {"content", "#include \"window.hpp\"\nbool window::launch() { return true; }\n"}});
  g.model.tool("report", report("fixed", "both compile"));
  auto r = g.start().task("собери проект");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 3);
  CHECK(g.model.calls[0].tier == "medium");
  const auto asked = g.sent(0);
  CHECK(base::contains(asked, "You are the REPAIR agent"));
  CHECK(base::contains(asked, "== physics (1 error(s))"));
  CHECK(base::contains(asked, "== window (1 error(s))"));
  CHECK(base::contains(asked, "=== blocks/physics/impl/physics.cpp"));
  CHECK(base::contains(test::read(g.d / "blocks/physics/impl/physics.cpp"), "physics::move"));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "repair: blocks/physics/impl/physics.cpp, blocks/window/impl/window.cpp"), t);
  CHECK(g.tests.checks == 2);
}

TEST_CASE("finish: the repair goes on while it makes progress, on a stronger model when it makes none, and then says what is left") {
  Game g;
  SUBCASE("with the models of karkas.toml") {}
  SUBCASE("in the mode mcp, where it names none (T-0021)") {
    g.cfg.agents_mode = "mcp";
    g.cfg.models.clear();
  }
  // physics is fixed and uncovers player; then nothing moves any more.
  g.tests.check_fn = states({broken({"physics"}), broken({"player"}), broken({"player"})});
  for (int i = 0; i < 3; ++i) g.model.tool("report", report("failed", "try " + std::to_string(i)));
  auto r = g.start().task("build the project");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 3);
  CHECK(g.model.calls[0].tier == "medium");
  CHECK(g.model.calls[1].tier == "medium");  // physics builds now: progress
  CHECK(g.model.calls[2].tier == "strong");  // the same error twice
  CHECK(base::contains(g.sent(2), "session 1 (medium)"));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  escalated"), t);
  CHECK_MESSAGE(base::contains(t, "player does not build"), t);
}

TEST_CASE("finish: what a repair session is asked fits into one turn of an MCP client, however much is broken") {
  // Claude Code and OpenCode cut a tool result at 50,000 characters: the first measurement ended with "the first turn's
  // text was too large to be read".
  Game g;
  std::string body;
  for (int i = 0; i < 400; ++i) body += "int part_" + std::to_string(i) + "(int x) { return x; }\n";
  for (const std::string id : {"physics", "input", "window", "player"}) test::write(g.d / ("blocks/" + id + "/impl/" + id + ".cpp"), body);
  auto run = broken({"physics", "input", "window", "player"});
  for (const std::string id : {"physics", "input", "window", "player"}) {
    for (int i = 0; i < 100; ++i) run.errors.push_back("blocks/" + id + "/impl/" + id + ".cpp:" + std::to_string(i) + ":1: error: " + std::string(300, 'x'));
  }
  g.tests.check_fn = states({run, whole()});
  g.model.tool("report", report("fixed", "all compile"));
  auto r = g.start().task("build the project");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto asked = g.sent(0);
  CHECK_MESSAGE(asked.size() < 44000, asked.size());
  for (const std::string id : {"physics", "input", "window", "player"}) {
    CHECK_MESSAGE(base::contains(asked, id + " does not build"), id);
    CHECK_MESSAGE(base::contains(asked, "=== blocks/" + id + "/impl/" + id + ".cpp"), id);
  }
  CHECK(base::contains(asked, "int part_399("));  // as many files as fit are there
}

TEST_CASE("finish: a build that ends at once without a model is not tried again and again") {
  Game g;
  g.tests.check_fn = states({broken({"physics"})});
  auto r = g.start().task("build the project");  // the script is empty: every request fails
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.model.calls.size() == 1);
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "the repair agent did not answer"), t);
}

TEST_CASE("finish: a build ticket whose project builds but does not do what its cards say is not done") {
  Game g;
  test::write(g.d / "blocks/app/impl/main.cpp", "int main() { return 0; }\n");  // no window, no input, no player
  g.model.then([&](const models::Request&) {
    return test::tool_response("write_file", {{"path", "blocks/app/impl/main.cpp"},
                                              {"content", "#include \"input.hpp\"\n#include \"player.hpp\"\n#include \"window.hpp\"\n"
                                                          "int main() { return window::launch() ? input::poll() + player::step() : 1; }\n"}});
  });
  g.model.tool("report", report("fixed", "the window opens"));
  auto r = g.start().task("собери проект");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 2);
  CHECK_MESSAGE(base::contains(g.sent(0), "app: the card calls window:launch, the code never does"), g.sent(0));
  CHECK(base::contains(g.ticket(), "status  closed"));
}

TEST_CASE("finish: a build ticket of a whole project goes to the orchestrator as before") {
  Game g;
  g.model.tool("close", {{"verdict", "done"}, {"note", "it builds"}});
  auto r = g.start().task("собери проект");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 1);
  CHECK(base::contains(g.ticket(), "status  closed"));
}

TEST_CASE("finish: a build and more is repaired first, then the orchestrator goes on with a project that builds") {
  Game g;
  g.tests.check_fn = states({broken({"physics"}), whole()});
  g.model.tool("report", report("fixed", "physics compiles"));
  g.model.tool("dispatch", dispatch("player"));
  g.model.tool("report", report("done", "double jump"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "all in place"}});
  auto r = g.start().task("fix the build and add a double jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 4);
  CHECK(base::contains(g.sent(1), "the whole project builds now"));
  CHECK(base::contains(g.ticket(), "status  closed"));
}

TEST_CASE("finish: what was broken before the ticket neither ends a plan nor is the worker's fault") {
  Game g;
  // window is broken from the start; player and input do not use it.
  g.tests.check_fn = states({broken({"window"}), broken({"window"}), whole()});
  g.tests.fn = [](const std::vector<std::string>&) { return broken({"window"}); };
  g.model.tool("dispatch", dispatch("input", {"player"}));
  g.model.tool("report", report("done", "a key for the jump"));
  g.model.tool("report", report("done", "the jump"));
  g.model.tool("report", report("fixed", "the window compiles"));  // before closing the project has to build
  auto r = g.start().task("a double jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 4, g.ticket());
  CHECK(base::contains(g.sent(1), "Broken before this ticket and not yours: window"));
  CHECK(base::contains(g.sent(3), "You are the REPAIR agent"));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_FALSE(base::contains(t, "REGRESSION"));
}

TEST_CASE("finish: a worker whose own block does not build is not excused by what was broken elsewhere") {
  Game g;
  g.cfg.attempts_before_escalation = 1;
  g.tests.check_fn = states({broken({"window"})});
  g.tests.fn = [](const std::vector<std::string>&) { return broken({"input", "window"}); };
  g.model.tool("dispatch", dispatch("input"));
  for (int i = 0; i < 3; ++i) g.model.tool("report", report("done"));
  auto r = g.start().task("a key for the jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.model.calls.size() == 4);  // cheap, medium, strong: none of them accepted
  CHECK(base::contains(g.ticket(), "status  escalated"));
}

TEST_CASE("finish: a block breaks another one and the plan goes on, what is left is repaired before closing") {
  Game g;
  g.tests.check_fn = states({whole(), failing("app", "unit: starts (blocks/app/tests/unit/a.cpp:3)"), whole()});
  g.tests.fn = [n = 0](const std::vector<std::string>&) mutable {
    return ++n == 2 ? failing("player", "contract: steps (blocks/player/tests/contract/p.cpp:3)") : whole();  // the regression check of physics
  };
  g.model.tool("dispatch", dispatch("physics", {"player"}));
  g.model.tool("report", report("done", "gravity"));
  g.model.tool("report", report("done", "uses gravity"));
  g.model.tool("report", report("fixed", "app follows"));
  auto r = g.start().task("gravity");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 4, g.ticket());
  CHECK(base::contains(g.sent(3), "app: unit: starts (blocks/app/tests/unit/a.cpp:3) fails"));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "after physics: player: contract: steps"), t);
}

TEST_CASE("finish: done is not done while the changed block leaves out a call of its card") {
  Game g;
  test::write(g.d / "blocks/app/impl/main.cpp", "#include \"input.hpp\"\n#include \"player.hpp\"\nint main() { return input::poll() + player::step(); }\n");
  g.model.tool("dispatch", dispatch("app"));
  g.model.tool("report", report("done", "the game starts"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "it runs"}});
  for (int i = 0; i < 3; ++i) g.model.tool("report", report("failed", "no idea"));
  auto r = g.start().task("start the game in its window");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  escalated"), t);
  CHECK_MESSAGE(base::contains(t, "app: the card calls window:launch, the code never does"), t);
}

TEST_CASE("finish: a scoped ticket does not touch a broken block outside its scope and closes with a word about it") {
  Game g;
  g.tests.check_fn = states({broken({"window"})});
  g.tests.fn = [](const std::vector<std::string>&) { return whole(); };
  g.model.tool("report", report("done", "a key for the jump"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "in place"}});
  auto r = g.start().task("a key for the jump", "input");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.model.calls.size() == 2);  // nobody repairs the window
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "window does not build (outside the scope of the ticket)"), t);
}

TEST_CASE("finish: a block whose neighbour was broken before waits for the repair, not for three models") {
  Game g;
  g.tests.check_fn = states({broken({"physics"}), whole()});
  g.model.tool("dispatch", dispatch("player"));
  g.model.tool("report", report("fixed", "physics compiles"));  // the repair
  g.model.tool("report", report("done", "the jump"));           // the worker of player
  g.model.tool("close", {{"verdict", "done"}, {"note", "in place"}});
  auto r = g.start().task("a double jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 4, g.ticket());
  CHECK(base::contains(g.sent(1), "You are the REPAIR agent"));
  CHECK(base::contains(g.sent(2), "You are the WORKER"));
  CHECK(base::contains(g.ticket(), "status  closed"));
}

TEST_CASE("finish: the blocks of a plan go in the order of their links") {
  Game g;
  g.model.tool("dispatch", dispatch("app", {"player", "input", "physics"}));
  for (int i = 0; i < 4; ++i) g.model.tool("report", report("done", "part " + std::to_string(i)));
  auto r = g.start().task("gravity");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 5, g.ticket());
  const std::vector<std::string> order = {"input", "physics", "player", "app"};
  for (std::size_t i = 0; i < order.size(); ++i) {
    CHECK_MESSAGE(base::contains(g.ticket(), "pick=" + order[i] + " "), order[i]);
    CHECK_MESSAGE(base::contains(g.sent(i + 1), "purpose does " + order[i]), order[i]);
  }
  CHECK(base::contains(g.ticket(), "the plan in the order of the links"));
}

TEST_CASE("finish: a header its card describes is written by the program before any agent, only when the build needs it") {
  Game g;
  std::filesystem::remove_all(g.d / "blocks/window/api");
  g.tests.check_fn = states({broken({"app"}), whole()});
  g.model.tool("close", {{"verdict", "done"}, {"note", "nothing left"}});
  auto r = g.start().task("собери проект");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(test::read(g.d / "blocks/window/api/window.hpp"), "bool launch();"));
  CHECK(base::contains(g.ticket(), "Karkas wrote blocks/window/api/window.hpp from the card"));
  CHECK(g.model.calls.size() == 1);

  Game h;
  std::filesystem::remove_all(h.d / "blocks/window/api");
  h.model.tool("close", {{"verdict", "done"}, {"note", "nothing left"}});
  REQUIRE(h.start().task("a title screen"));
  CHECK_FALSE(std::filesystem::exists(h.d / "blocks/window/api"));  // it builds without: the project's own way
}

TEST_CASE("finish: the worker of a block without a header may write it, although other api/ are frozen") {
  Game g;
  std::filesystem::remove_all(g.d / "blocks/window/api");
  REQUIRE(project::StateStore(g.d.path()).freeze_api("input", "0"));
  g.model.tool("dispatch", dispatch("window"));
  g.model.tool("write_file", {{"path", "api/window.hpp"}, {"content", "#pragma once\nnamespace window { bool launch(); }\n"}});
  g.model.tool("report", report("done", "the header"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "in place"}});
  auto r = g.start().task("window gets its header");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(g.sent(1), "there is no header yet: create api/window.hpp"));
  CHECK(std::filesystem::exists(g.d / "blocks/window/api/window.hpp"));
}

TEST_CASE("finish: a stop during the repair leaves the ticket open, nothing escalates") {
  Game g;
  g.tests.check_fn = states({broken({"physics"})});
  g.model.then([&](const models::Request&) {
    base::request_cancel();
    return test::tool_response("read_file", {{"path", "blocks/physics/impl/physics.cpp"}});
  });
  g.model.tool("report", report("fixed", "never reached"));
  auto r = g.start().task("build the project");
  base::reset_cancel();
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "cancelled");
  CHECK_MESSAGE(base::contains(g.ticket(), "status  open"), g.ticket());
  CHECK(g.model.calls.size() == 1);
}

TEST_CASE("finish: a stop during the last check leaves the ticket open too") {
  Game g;
  struct Stopped final : build::ITestService {
    int checks = 0;
    kk::Result<build::TestRun> build_and_test(const std::vector<std::string>&, bool) override { return whole(); }
    kk::Result<build::TestRun> compile_check(const std::vector<std::string>&) override { return whole(); }
    kk::Result<build::TestRun> check_project() override {
      if (++checks == 1) return whole();
      base::request_cancel();
      return kk::fail("build", "the build was ended");
    }
  } tests;
  agents::EngineOptions o;
  o.providers = g.model.factory();
  o.tests = &tests;
  auto e = agents::Engine::create(g.d.path(), g.cfg, o);
  REQUIRE(e);
  g.model.tool("dispatch", dispatch("input", {"player"}));
  g.model.tool("report", report("done", "a key"));
  g.model.tool("report", report("done", "a jump"));
  auto r = (*e)->task("a key for the jump");
  base::reset_cancel();
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "cancelled");
  CHECK_MESSAGE(base::contains(g.ticket(), "status  open"), g.ticket());
}

TEST_CASE("finish: a card the repair finds wrong waits for the human, with Auto it goes on at once") {
  Game g;
  g.tests.check_fn = states({broken({"player"})});
  json ask = report("needs_contract_change");
  ask["cause"] = "player needs the speed";
  ask["proposal"] = "~ @block physics\n+ fn speed() -> int";
  g.model.tool("report", ask);
  auto r = g.start().task("build the project");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.model.calls.size() == 1);
  CHECK_MESSAGE(base::contains(g.ticket(), "C-0001 needs human approval"), g.ticket());

  Game a;
  a.cfg.auto_approve = true;
  a.tests.check_fn = states({broken({"player"}), whole()});
  a.model.tool("report", ask);
  a.model.tool("report", report("fixed", "the speed is there"));
  auto q = a.start().task("build the project");
  REQUIRE_MESSAGE(q, (q ? "" : q.error().str()));
  CHECK(a.model.calls.size() == 2);
  CHECK_MESSAGE(base::contains(test::read(a.d / "blocks/physics/block.ksl"), "speed() -> int"), test::read(a.d / "blocks/physics/block.ksl"));
  CHECK_MESSAGE(base::contains(a.ticket(), "status  closed"), a.ticket());
}

TEST_CASE("finish: a project that cannot be checked at all goes on as before and says so") {
  Game g;
  struct NoCmake final : build::ITestService {
    kk::Result<build::TestRun> build_and_test(const std::vector<std::string>&, bool) override { return build::TestRun{true, true, "", {}, "tests ok\n"}; }
    kk::Result<build::TestRun> check_project() override { return kk::fail("build", "cmake was not found"); }
    kk::Result<build::TestRun> compile_check(const std::vector<std::string>&) override { return build::TestRun{true, true, "", {}, ""}; }
  } none;
  agents::EngineOptions o;
  o.providers = g.model.factory();
  o.tests = &none;
  auto e = agents::Engine::create(g.d.path(), g.cfg, o);
  REQUIRE(e);
  g.model.tool("dispatch", dispatch("input"));
  g.model.tool("report", report("done", "a key"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "in place"}});
  auto r = (*e)->task("a key for the jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(g.ticket(), "the project could not be checked before the work: cmake was not found"));
  CHECK(base::contains(g.ticket(), "status  closed"));
}

TEST_CASE("finish: real build - a broken game is whole after one start of one ticket") {
  Game g;
  std::filesystem::remove_all(g.d / "blocks/window/api");  // the program writes it
  test::write(g.d / "blocks/window/impl/window.cpp", "namespace window {\nbool launch() { return true; }\n}\n");
  test::write(g.d / "blocks/physics/impl/physics.cpp", "#include \"physic.hpp\"\nnamespace physics {\nint move(int x) { return x + 1; }\n}\n");
  test::write(g.d / "blocks/app/impl/main.cpp", "#include \"input.hpp\"\n#include \"player.hpp\"\nint main() { return input::poll() + player::step() > 100; }\n");
  g.model.then([&](const models::Request& req) {
    const auto text = test::ScriptedModel::request_text(req);
    CHECK_MESSAGE(base::contains(text, "physic.hpp"), text);
    CHECK_MESSAGE(base::contains(text, "app: the card calls window:launch"), text);
    return test::tool_response("edit_file", {{"path", "blocks/physics/impl/physics.cpp"}, {"old", "physic.hpp"}, {"new", "physics.hpp"}});
  });
  g.model.tool("write_file", {{"path", "blocks/app/impl/main.cpp"},
                              {"content", "#include \"input.hpp\"\n#include \"player.hpp\"\n#include \"window.hpp\"\nint main() {\n"
                                          "  if (!window::launch()) return 1;\n  return input::poll() + player::step() > 100;\n}\n"}});
  g.model.tool("build", json::object());
  g.model.then([&](const models::Request& req) {
    CHECK(base::contains(test::ScriptedModel::request_text(req), "build ok"));
    return test::tool_response("report", report("fixed", "it builds and opens its window"));
  });
  auto r = g.start(false).task("собери проект");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
  CHECK(std::filesystem::exists(g.d / "blocks/window/api/window.hpp"));
}

TEST_CASE("finish: what the last block of a plan says other blocks still need keeps the ticket open (ADR 0086)") {
  Game g;
  g.tests.check_fn = states({whole()});
  json last = report("done", "the player jumps");
  last["left"] = json::array({{{"block", "input"}, {"what", "poll must report the jump key"}}, {{"block", "player"}, {"what", "itself"}}});
  g.model.tool("dispatch", dispatch("physics", {"player"}));
  g.model.tool("report", report("done", "gravity"));
  g.model.tool("report", last);
  g.model.tool("dispatch", dispatch("input"));
  g.model.tool("report", report("done", "the jump key"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "all in place"}});
  auto r = g.start().task("add a jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 6);
  CHECK_MESSAGE(base::contains(g.sent(3), "- input: poll must report the jump key (asked by player)"), g.sent(3));
  CHECK_FALSE(base::contains(g.sent(3), "- player: itself"));
  CHECK_MESSAGE(base::contains(g.sent(4), "poll must report the jump key"), g.sent(4));  // its worker reads what was asked
  CHECK_FALSE(base::contains(g.sent(5), "asked by player"));                             // done: not asked any more
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "fix     input: the jump key"), t);
}

TEST_CASE("finish: a bug whose fixed block names another one goes on with it instead of closing (ADR 0086)") {
  Game g;
  g.tests.check_fn = states({whole()});
  json first = report("fixed", "the window opens");
  first["left"] = json::array({{{"block", "app"}, {"what", "call window::present"}}});
  g.model.tool("dispatch", dispatch("window"));
  g.model.tool("report", first);
  g.model.tool("dispatch", dispatch("app"));
  g.model.tool("report", report("fixed", "presents every frame"));
  auto r = g.start().debug("the window stays black", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 4);
  CHECK_MESSAGE(base::contains(g.sent(2), "- app: call window::present (asked by window)"), g.sent(2));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "fix     window: the window opens"), t);
  CHECK_MESSAGE(base::contains(t, "presents every frame"), t);
}

TEST_CASE("finish: a block that was done may be sent again for what another one asks of it, not for ever (ADR 0086)") {
  Game g;
  g.tests.check_fn = states({whole()});
  auto asks = [](const std::string& of) {
    json j = report("done", "its half");
    j["left"] = json::array({{{"block", of}, {"what", "the other half"}}});
    return j;
  };
  g.model.tool("dispatch", dispatch("physics", {"player"}));
  g.model.tool("report", report("done", "gravity"));
  for (int i = 0; i < 3; ++i) {
    g.model.tool("report", asks("physics"));
    g.model.tool("dispatch", dispatch("physics"));
    g.model.tool("report", asks("player"));
    g.model.tool("dispatch", dispatch("player"));
  }
  g.model.tool("close", {{"verdict", "done"}, {"note", "enough"}});
  auto r = g.start().task("add a jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_MESSAGE(base::contains(g.sent(3), "- physics: the other half (asked by player)"), g.sent(3));
  bool refused = false;
  for (std::size_t i = 4; i < g.model.calls.size(); ++i) refused = refused || base::contains(g.sent(i), "already answered in this run");
  CHECK(refused);
}

TEST_CASE("finish: an unknown block in what is left is refused, one outside the scope is said to the human (ADR 0086)") {
  Game g;
  g.tests.check_fn = states({whole()});
  json bad = report("fixed", "its part");
  bad["left"] = json::array({{{"block", "nowhere"}, {"what", "x"}}});
  json outside = report("fixed", "its part");
  outside["left"] = json::array({{{"block", "app"}, {"what", "call it"}}});
  g.model.tool("report", bad);
  g.model.tool("report", outside);
  auto r = g.start().debug("the window stays black", {}, "human", "window");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 2);
  CHECK_MESSAGE(base::contains(g.sent(1), "unknown block 'nowhere'"), g.sent(1));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "outside the scope: app: call it"), t);
}

TEST_CASE("finish: a block whose card an approved change made right may be sent again in the same run (ADR 0086)") {
  Game g;
  g.cfg.auto_approve = true;
  g.tests.check_fn = states({whole()});
  json unclear = report("needs_info");
  unclear["cause"] = "the card does not say how high";
  g.model.tool("dispatch", dispatch("physics"));
  g.model.tool("report", unclear);
  g.model.tool("propose_change", {{"reason", "say it"}, {"diff", "~ @block physics\n+ note a jump is 3 tiles high"}});
  g.model.tool("dispatch", dispatch("physics"));
  g.model.tool("report", report("done", "3 tiles"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "all in place"}});
  auto r = g.start().task("add a jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 6);
  CHECK_MESSAGE(base::contains(g.sent(4), "You are the WORKER"), g.sent(4));
  CHECK_MESSAGE(base::contains(g.ticket(), "fix     physics: 3 tiles"), g.ticket());
}

TEST_CASE("finish: a done block whose card a later change touched is asked for the rest (ADR 0086)") {
  Game g;
  g.cfg.auto_approve = true;
  g.tests.check_fn = states({whole()});
  g.model.tool("dispatch", dispatch("physics"));
  g.model.tool("report", report("done", "gravity"));
  g.model.tool("propose_change", {{"reason", "the player needs the height"}, {"diff", "~ @block physics\n+ note a jump is 3 tiles high"}});
  g.model.tool("dispatch", dispatch("physics"));
  g.model.tool("report", report("done", "3 tiles"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "all in place"}});
  auto r = g.start().task("add a jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 6, g.ticket());
  CHECK_MESSAGE(base::contains(g.sent(3), "- physics: its card changed after it was done (C-0001"), g.sent(3));
  CHECK_MESSAGE(base::contains(g.sent(4), "You are the WORKER"), g.sent(4));
  CHECK_MESSAGE(base::contains(g.ticket(), "fix     physics: 3 tiles"), g.ticket());
}

TEST_CASE("finish: a plan that ends on a block which uses a skeleton is not done (ADR 0086)") {
  Game g;
  g.tests.check_fn = states({whole()});
  test::write(g.d / "blocks/physics/impl/physics.cpp", "// karkas:skeleton\n#include \"physics.hpp\"\nnamespace physics {\nint move(int) { return {}; }\n}\n");
  g.model.tool("dispatch", dispatch("input", {"player"}));
  g.model.tool("report", report("done", "the key"));
  g.model.tool("report", report("done", "the jump"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "the physics comes in another ticket"}});
  auto r = g.start().task("add a jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 4, g.ticket());
  CHECK_MESSAGE(base::contains(g.sent(3), "- physics: its code is still the generated skeleton and player uses it"), g.sent(3));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("finish: a page that stopped loading its script after the ticket goes to the repair (ADR 0086)") {
  Site g;
  g.cfg.tester_on = false;  // the look at a repair has its own tests (ADR 0100)
  g.tests.check_fn = states({whole()});
  g.model.tool("write_file", {{"path", "gallery.js"}, {"content", "export function render(root) { return root; }\n"}});
  g.model.tool("report", report("fixed", "as a module"));
  g.model.tool("write_file", {{"path", "blocks/gallery/gallery.js"}, {"content", "var gallery = { render: function (root) { return root; } };\n"}});
  g.model.tool("report", report("fixed", "a classic script again"));
  auto r = g.start().debug("the pictures are missing", {}, "human", "gallery");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 4, g.ticket());
  const auto asked = g.sent(2);
  CHECK_MESSAGE(base::contains(asked, "You are the REPAIR agent"), asked);
  CHECK_MESSAGE(base::contains(asked, "app: the page loads ../gallery/gallery.js as a classic script"), asked);
  CHECK_MESSAGE(base::contains(asked, "=== blocks/app/index.html"), asked);
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("finish: a file the page of a changed block loads and nobody wrote keeps the ticket open, elsewhere it is only said (ADR 0086)") {
  Site g;
  g.cfg.tester_on = false;  // the look at a repair has its own tests (ADR 0100)
  std::filesystem::remove(g.d / "blocks/theme/theme.css");
  g.tests.check_fn = states({whole()});
  g.model.tool("write_file", {{"path", "gallery.js"}, {"content", "var gallery = { render: function (root) { root.x = 1; } };\n"}});
  g.model.tool("report", report("fixed", "a fix of the gallery"));
  auto r = g.start().debug("the pictures are missing", {}, "human", "gallery");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.model.calls.size() == 2);
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
  CHECK_MESSAGE(base::contains(g.ticket(), "which does not exist (as before the ticket)"), g.ticket());

  Site a;
  a.cfg.tester_on = false;
  std::filesystem::remove(a.d / "blocks/theme/theme.css");
  a.tests.check_fn = states({whole()});
  a.model.tool("dispatch", dispatch("app"));
  a.model.tool("write_file", {{"path", "app.js"}, {"content", "gallery.render(document.querySelector('main'));\n"}});
  a.model.tool("report", report("fixed", "the right root"));
  a.model.tool("write_file", {{"path", "blocks/theme/theme.css"}, {"content", "body { margin: 0 }\n"}});
  a.model.tool("report", report("fixed", "the stylesheet"));
  auto q = a.start().debug("the pictures are missing", {});
  REQUIRE_MESSAGE(q, (q ? "" : q.error().str()));
  REQUIRE_MESSAGE(a.model.calls.size() == 5, a.ticket());
  CHECK_MESSAGE(base::contains(a.sent(3), "app: the page loads ../theme/theme.css, which does not exist"), a.sent(3));
  CHECK_MESSAGE(base::contains(a.ticket(), "status  closed"), a.ticket());
}

TEST_CASE("finish: a group in what is left is refused with the blocks that have code in it (ADR 0086)") {
  Site g;
  g.cfg.tester_on = false;  // the look at a repair has its own tests (ADR 0100)
  g.card("ui", "kind group\n");
  g.card("ui.menu", "kind leaf\nthread ui\nfn show() -> void\n");
  g.tests.check_fn = states({whole()});
  g.model.tool("write_file", {{"path", "gallery.js"}, {"content", "var gallery = { render: function (root) { root.x = 1; } };\n"}});
  auto left = report("fixed", "the pictures");
  left["left"] = json::array({{{"block", "ui"}, {"what", "a menu entry"}}});
  g.model.tool("report", left);
  g.model.tool("report", report("fixed", "the pictures"));
  auto r = g.start().debug("the pictures are missing", {}, "human", "gallery");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 3, g.ticket());
  CHECK_MESSAGE(base::contains(g.sent(2), "left: ui is a group; name a block inside it: ui.menu"), g.sent(2));
}

TEST_CASE("finish: a forgotten include of the standard library is added by the program, no model is asked (ADR 0088)") {
  Game g;
  const std::string file = "blocks/physics/impl/physics.cpp";
  build::TestRun lacks;
  lacks.broken = {"physics"};
  lacks.errors = {file + ":3:6: error: 'vector' in namespace 'std' does not name a template type",
                  file + ":4:3: error: 'sort' is not a member of 'std'; did you mean 'qsort'?",
                  file + ":5:3: error: ‘memcpy’ was not declared in this scope"};
  lacks.build_summary = base::join(lacks.errors, "\n");
  lacks.text = "build failed\n";
  g.tests.check_fn = states({lacks, whole()});
  auto r = g.start().task("собери проект");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.model.calls.empty());
  const auto code = test::read(g.d / file);
  CHECK_MESSAGE(code.starts_with("#include \"physics.hpp\"\n#include <algorithm>\n#include <cstring>\n#include <vector>\n"), code);
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "#include <vector>"), t);
}

TEST_CASE("finish: an include the file has already, or an error of another kind, goes to the repair agent") {
  Game g;
  const std::string file = "blocks/physics/impl/physics.cpp";
  test::write(g.d / file, "#include <vector>\n" + test::read(g.d / file));
  build::TestRun lacks;
  lacks.broken = {"physics"};
  lacks.errors = {file + ":3:6: error: 'vector' in namespace 'std' does not name a template type", file + ":4:1: error: no such thing"};
  lacks.text = "build failed\n";
  g.tests.check_fn = states({lacks, whole()});
  g.model.tool("report", report("fixed", "done"));
  REQUIRE(g.start().task("build the project"));
  CHECK(g.model.calls.size() == 1);
}

TEST_CASE("finish: tests that were ended before the ticket excuse nothing that fails after it (ADR 0100, T-0018)") {
  Game g;
  g.tests.check_fn = states({hanging(), own_tests("FAILED (exit 8)"), whole()});
  g.model.tool("dispatch", dispatch("input"));
  g.model.tool("report", report("done", "a key for the jump"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "in place"}});
  g.model.tool("report", report("fixed", "the tests pass"));
  auto r = g.start().task("a key for the jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto t = g.ticket();
  REQUIRE_MESSAGE(g.model.calls.size() == 4, t);
  CHECK(base::contains(g.sent(3), "You are the REPAIR agent"));
  CHECK_MESSAGE(base::contains(t, "before the work: the tests were not finished (it wrote nothing for 600 s)"), t);
  CHECK_FALSE_MESSAGE(base::contains(t, "some tests fail"), t);
  CHECK_FALSE_MESSAGE(base::contains(t, "as before the ticket"), t);
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
}

TEST_CASE("finish: tests that hang after the work go to the repair agent, the ticket closes once they end (ADR 0100)") {
  Game g;
  g.tests.check_fn = states({whole(), hanging(), whole()});
  g.model.tool("dispatch", dispatch("input"));
  g.model.tool("report", report("done", "a key for the jump"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "in place"}});
  g.model.tool("report", report("fixed", "nobody waits any more"));
  auto r = g.start().task("a key for the jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto t = g.ticket();
  REQUIRE_MESSAGE(g.model.calls.size() == 4, t);
  const auto asked = g.sent(3);
  CHECK(base::contains(asked, "You are the REPAIR agent"));
  CHECK_MESSAGE(base::contains(asked, "the tests do not end any more: it wrote nothing for 600 s"), asked);
  CHECK_MESSAGE(base::contains(asked, "the player waits for a wall"), asked);
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
}

TEST_CASE("finish: tests that hang before and after the work leave the ticket not checked, and nobody repairs them (ADR 0100)") {
  Game g;
  g.tests.check_fn = states({hanging()});
  g.model.tool("dispatch", dispatch("input"));
  g.model.tool("report", report("done", "a key for the jump"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "in place"}});
  auto r = g.start().task("a key for the jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto t = g.ticket();
  CHECK_MESSAGE(g.model.calls.size() == 3, t);
  CHECK_FALSE_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "status  escalated"), t);
  CHECK_MESSAGE(base::contains(t, "not checked: the tests did not end (it wrote nothing for 600 s), before the ticket neither"), t);
  CHECK_MESSAGE(base::contains(t, "fix     input: a key for the jump"), t);
}

TEST_CASE("finish: a ticket that asks for a whole project repairs tests that hang (ADR 0100)") {
  Game g;
  g.tests.check_fn = states({hanging(), whole()});
  g.model.tool("report", report("fixed", "nobody waits any more"));
  auto r = g.start().task("Fix the errors of the project until it builds and its tests pass");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto t = g.ticket();
  REQUIRE_MESSAGE(g.model.calls.size() == 1, t);
  CHECK(base::contains(g.sent(0), "You are the REPAIR agent"));
  CHECK_MESSAGE(base::contains(g.sent(0), "the tests do not end: it wrote nothing for 600 s"), g.sent(0));
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
}

TEST_CASE("finish: a worker whose tests hang after its report hears it and tries again (ADR 0100)") {
  Game g;
  auto alone = hanging();
  alone.alone = true;  // the tests of its block: they are its matter, whatever hung before
  g.tests.check_fn = states({hanging(), whole()});
  g.tests.fn = [n = 0, alone](const std::vector<std::string>&) mutable { return ++n == 1 ? alone : whole(); };
  g.model.tool("dispatch", dispatch("input"));
  g.model.tool("report", report("done", "a key for the jump"));
  g.model.tool("report", report("done", "without a lock"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "in place"}});
  auto r = g.start().task("a key for the jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto t = g.ticket();
  REQUIRE_MESSAGE(g.model.calls.size() == 4, t);
  const auto again = g.sent(2);
  CHECK(base::contains(again, "You are the WORKER"));
  CHECK_MESSAGE(base::contains(again, "the tests did not end after the report: it wrote nothing for 600 s"), again);
  CHECK_MESSAGE(base::contains(again, "the player waits for a wall"), again);
  CHECK_FALSE_MESSAGE(base::contains(again, "tests fail after the report"), again);
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
}

TEST_CASE("finish: a worker is not blamed for tests of the project that hung before it (ADR 0100)") {
  Game g;
  g.tests.check_fn = states({hanging(), whole()});
  g.tests.fn = [](const std::vector<std::string>&) { return hanging(); };  // all of them run: the project has no way to run those of a block
  g.model.tool("dispatch", dispatch("input"));
  g.model.tool("report", report("done", "a key for the jump"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "in place"}});
  auto r = g.start().task("a key for the jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto t = g.ticket();
  CHECK_MESSAGE(g.model.calls.size() == 3, t);
  CHECK_MESSAGE(base::contains(t, "input: not checked by itself: the tests did not end (it wrote nothing for 600 s), before the ticket neither"), t);
  CHECK_FALSE_MESSAGE(base::contains(t, "what still fails was broken before the ticket"), t);
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);  // the check before closing saw them end
}

TEST_CASE("finish: each step runs the tests of its block, all of them run once more before the ticket closes (ADR 0100)") {
  Game g;
  g.tests.check_fn = states({whole()});
  g.model.tool("dispatch", dispatch("physics", {"player"}));
  g.model.tool("report", report("done", "gravity"));
  g.model.tool("report", report("done", "the player jumps"));
  g.model.tool("close", {{"verdict", "done"}, {"note", "in place"}});
  auto r = g.start().task("add a jump");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
  CHECK(g.tests.checks == 2);  // before the work and before closing
  CHECK(g.tests.all_calls.empty());
  REQUIRE_FALSE(g.tests.calls.empty());
  for (const auto& blocks : g.tests.calls) {
    REQUIRE_FALSE(blocks.empty());
    CHECK((base::contains(base::join(blocks, " "), "physics") || base::contains(base::join(blocks, " "), "player")));
  }
}
