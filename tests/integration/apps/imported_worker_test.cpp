#include <doctest/doctest.h>

#include "kk/agents/engine.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/edit/import.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/scripted.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("engine: approving an import writes the cards, and a worker works inside an imported block (ADR 0027)") {
  test::FixtureCopy p{"legacy"};
  test::ScriptedModel model;
  test::FakeTests tests;
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  auto e = agents::Engine::create(p.path(), test::test_config(), o);
  REQUIRE(e);
  auto plan = edit::plan_import(p.path(), {.whole = true});
  REQUIRE(plan);
  auto c = edit::ChangeStore(p.path()).create("import", "karkas import", plan->diff);
  REQUIRE(c);
  auto r = (*e)->approve(c->id);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(*r, "C-0001 approved: 8 card(s) written"));
  CHECK(base::contains(*r, "describe existing code"));
  CHECK_FALSE(base::contains(*r, "karkas expand"));  // the code exists, no api/ to write
  // The worker edits the files of its card where they are, the project's build checks it.
  model.tool("edit_file", {{"path", "src/game/player.cpp"}, {"old", "pos_.x + dt"}, {"new", "pos_.x + 2 * dt"}});
  model.tool("report", {{"status", "done"}, {"fix", "the player moves twice as fast"}, {"files", {"src/game/player.cpp"}}, {"api", "unchanged"}});
  auto w = (*e)->run_worker("game.player", "", "make the player faster");
  CHECK_MESSAGE(w.status == "done", w.cause);
  CHECK(base::contains(test::read(p / "src/game/player.cpp"), "pos_.x + 2 * dt"));
  CHECK(w.api_note.empty());
  REQUIRE(model.calls.size() == 2);
  auto first = test::ScriptedModel::request_text(model.calls[0].req);
  CHECK(base::contains(first, "WORKER of one block of an imported project"));
  CHECK(base::contains(first, "=== src/game/hpp/player.hpp\n"));  // its header, whole
  CHECK(base::contains(first, "=== src/game/player.cpp\n"));      // its source, whole (small)
  CHECK(base::contains(first, "src/game/hpp/world.hpp"));         // the header of the linked block
  CHECK(base::contains(first, "IsWalkable"));
  CHECK(base::contains(first, "their public part is the contract"));
  CHECK_FALSE(base::contains(first, "tests/unit"));
  // The tester has no Karkas contract tests to write there.
  auto t = (*e)->run_tester("game.player");
  CHECK(t.status == "failed");
  CHECK(base::contains(t.cause, "project's own build and tests"));
}
