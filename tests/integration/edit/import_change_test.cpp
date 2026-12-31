#include <doctest/doctest.h>

#include <string>

#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/edit/import.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("changes: karkas import goes through a change and applies cleanly") {
  test::FixtureCopy p("legacy");
  auto plan = edit::plan_import(p.path(), {.whole = true});
  REQUIRE(plan);
  edit::ChangeStore store(p.path());
  auto c = store.create("import", "karkas import", plan->diff);
  REQUIRE(c);
  auto loaded = store.load(c->id);  // the change file parses back (files lines included)
  REQUIRE(loaded);
  CHECK(loaded->diff.size() == plan->diff.size());
  CHECK(base::contains(edit::preview_diff(p.path(), loaded->diff), "+files   src/game/hpp/player.hpp src/game/player.cpp"));
  auto r = edit::apply_diff(p.path(), loaded->diff);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  for (const auto& i : r->issues) MESSAGE(i.str());
  CHECK(r->issues.empty());
  CHECK(r->files.size() == 8);
  auto s = project::load_schema(p.path());
  REQUIRE(s);
  CHECK(s->find("game.player")->external());
  CHECK(test::read(p / "src/game/player.cpp").find("Player::Update") != std::string::npos);  // code untouched
}
