#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>

#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/project/model.hpp"
#include "kk/test/legacy.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

TEST_CASE("imported change: a new block with code and no files gets them as the project names its files (ADR 0030)") {
  Legacy p;
  // Lower-case files, sources in src/game/, headers in src/game/hpp/ (the siblings of game.*).
  auto named = edit::name_new_block_files(p.path(), "+ @block game.hud\n+ purpose the hud\n+ kind leaf\n+ thread main\n"
                                                      "+ note types: Hud\n+ fn draw() -> void\n~ @block game.main\n+ call game.hud:draw\n");
  CHECK_MESSAGE(base::contains(named, "+ @block game.hud\n+ files   src/game/hud.cpp src/game/hpp/hud.hpp\n"), named);
  // A header-only shared block gets a header only; a block with files keeps them; a group gets none.
  named = edit::name_new_block_files(p.path(), "+ @block game.items\n+ purpose item list\n+ kind shared\n"
                                                 "+ @block game.save\n+ purpose saving\n+ kind leaf\n+ files src/game/save.cpp\n"
                                                 "+ @block game.parts\n+ purpose parts\n+ kind group\n");
  CHECK_MESSAGE(base::contains(named, "+ @block game.items\n+ files   src/game/hpp/items.hpp\n"), named);
  CHECK(base::contains(named, "+ files src/game/save.cpp\n"));
  CHECK_FALSE(base::contains(named, "+ @block game.parts\n+ files"));
  // Endless Sky's naming: CamelCase files, the type of the note.
  p.card("ui", "purpose screens\nkind group\n");
  p.card("ui.info", "purpose the player info panel\nkind leaf\nthread main\nfiles src/ui/PlayerInfoPanel.cpp src/ui/PlayerInfoPanel.h\n");
  named = edit::name_new_block_files(p.path(), "+ @block ui.pilot_statistics\n+ purpose the statistics panel\n+ kind leaf\n"
                                                 "+ thread main\n+ note types: PilotStatisticsPanel (a Panel)\n");
  CHECK_MESSAGE(base::contains(named, "+ files   src/ui/PilotStatisticsPanel.cpp src/ui/PilotStatisticsPanel.h\n"), named);
  // Through propose_change the card of the approved change names the files.
  auto c = edit::propose_change(p.path(), "orchestrator T-0001", "a hud",
                                  "+ @block game.hud\n+ purpose the hud\n+ kind leaf\n+ thread main\n+ fn draw() -> void\n");
  REQUIRE_MESSAGE(c, (c ? "" : c.error().str()));
  CHECK(std::any_of(c->diff.begin(), c->diff.end(), [](const project::DiffLine& d) {
    return d.text.starts_with("files") && base::contains(d.text, "src/game/hud.cpp src/game/hpp/hud.hpp");
  }));
}

TEST_CASE("imported change: a project of Karkas's own keeps a new block without files (ADR 0030)") {
  test::FixtureCopy p("wavkit");
  const std::string diff = "+ @block dsp.sparkle\n+ purpose short visual sparkles\n+ kind leaf\n+ thread main\n+ fn spark(int) -> void\n";
  CHECK(edit::name_new_block_files(p.path(), diff) == diff);
}
