// Blocks whose code lives in existing files ("files", docs/adr/0009): index roles,
// statuses, include resolution and drift checks without false alarms.
#include <doctest/doctest.h>

#include <algorithm>

#include "kk/code/analyzer.hpp"
#include "kk/code/drift.hpp"
#include "kk/code/gen.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/index/index.hpp"
#include "kk/index/views.hpp"
#include "kk/test/support.hpp"
#include "kk/test/legacy.hpp"

using namespace kk;
using namespace kk::test;

TEST_CASE("imported blocks: a missing link is still drift, generation leaves the code alone") {
  Legacy p;
  p.card("game.player", "purpose the player\nkind leaf\nthread main\nfiles src/game/player.cpp src/game/hpp/player.hpp\n"
                        "fn update(float, World) -> void\nfn position() -> Vec2\nfn bag() -> Inventory\n"
                        "use game.inventory\nuse util.math\n");
  auto d = code::check_drift(p.schema());
  REQUIRE(!d.empty());
  CHECK(d[0].code == "D02");
  CHECK(d[0].block == "game.player");
  CHECK(core::contains(d[0].message, "includes game.world api without link"));
  // fn missing from the header is reported as usual.
  p.card("util.math", "purpose math\nkind leaf\nthread main\nfiles src/util/math.c src/util/math.h\n"
                      "fn clampf(float, float, float) -> float\nfn lerp(float, float, float) -> float\n");
  auto d4 = code::check_drift(p.schema());
  CHECK(std::any_of(d4.begin(), d4.end(), [](const core::Issue& i) { return i.code == "D04" && core::contains(i.message, "lerp"); }));
  // skel/mocks/probe never write into imported blocks.
  auto g = code::write_skel(p.schema(), "all");
  REQUIRE(g);
  CHECK(g->written.empty());
  auto m = code::write_mocks(p.schema(), "all");
  REQUIRE(m);
  CHECK(m->written.empty());
}
