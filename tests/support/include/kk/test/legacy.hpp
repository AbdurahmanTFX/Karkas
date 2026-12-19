#pragma once
// An existing C++ program with cards over its files.
#include <doctest/doctest.h>

#include <string>

#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"

namespace kk::test {

// The legacy fixture with hand-written cards over its existing files (as in code/tests/imported_test).
struct Legacy : test::FixtureCopy {
  Legacy() : FixtureCopy("legacy") {
    card("game", "purpose game objects\nkind group\n");
    card("game.main", "purpose entry point\nkind entry\nthread main\nfiles src/game/main.cpp\n"
                      "call game.world:update\ncall game.world:draw\ncall game.player:update\n"
                      "call game.player:position\ncall game.player:bag\ncall util.camera:follow\n");
    card("game.world", "purpose the island\nkind leaf\nthread main\nfiles src/game/world.cpp src/game/hpp/world.hpp\n"
                       "fn update(float) -> void\nfn is_walkable(Vec2) -> bool\nfn draw() -> void\ncall util.math:clampf\n");
    card("game.player", "purpose the player\nkind leaf\nthread main\nfiles src/game/player.cpp src/game/hpp/player.hpp\n"
                        "fn update(float, World) -> void\nfn position() -> Vec2\nfn bag() -> Inventory\n"
                        "call game.world:is_walkable\nuse game.inventory\nuse util.math\n");
    card("game.inventory", "purpose items\nkind shared\nfiles src/game/hpp/inventory.hpp\n");
    card("util", "purpose helpers\nkind group\n");
    card("util.camera", "purpose camera\nkind leaf\nthread main\nfiles src/util/camera.cpp src/util/hpp/camera.hpp\n"
                        "fn follow(Vec2, float) -> void\nfn screen_to_world(Vec2) -> Vec2\nfn zoom() -> float\n"
                        "call util.math:clampf\n");
    card("util.math", "purpose math\nkind leaf\nthread main\nfiles src/util/math.c src/util/math.h\n"
                      "fn clampf(float, float, float) -> float\n");
  }
  void card(const std::string& id, const std::string& body) {
    test::write(path() / "blocks" / project::id_to_rel_path(id) / "block.ksl", "@block " + id + "\n" + body);
  }
  project::Schema schema() {
    auto s = project::load_schema(path());
    REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
    return *s;
  }
};

}  // namespace kk::test
