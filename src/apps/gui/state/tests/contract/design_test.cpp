// The sketch of the window (docs/adr/0035, 0099): drawn here, given to the agents by a command that writes the file too.
#include <doctest/doctest.h>

#include <filesystem>
#include <string>

#include "kk/agents/prototype.hpp"
#include "kk/gui/design.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("design: what the engine wrote about a sketch stays when the human goes on drawing (ADR 0099)") {
  test::TempDir d{"design"};
  test::write(d / "project.ksl", "@project player\nidea    plays files\nlang    cpp\n");
  gui::Worker worker(d.path(), project::Config{}, {});
  gui::GuiSettings settings;
  gui::State state(worker, settings, false, d.path(), {});
  gui::Design design(state);
  design.sketch.blocks = {{.name = "io", .purpose = "", .kind = "", .x = 0, .y = 0}, {.name = "ui", .purpose = "", .kind = "", .x = 200, .y = 0}};
  design.save();
  // The command marks it as given, with the name the architect took for a block.
  auto given = agents::load_sketch(d.path()).value();
  given.sent = "design";
  given.sent_at = 42;
  given.map["io"] = "files";
  REQUIRE(agents::save_sketch(d.path(), given));
  std::filesystem::last_write_time(agents::sketch_path(d.path()), std::filesystem::file_time_type::clock::now() + std::chrono::seconds(2));
  design.sketch.blocks[1].x = 300;
  design.save();
  const auto now = agents::load_sketch(d.path()).value();
  CHECK(now.blocks[1].x == 300.0f);
  CHECK(now.sent == "design");
  CHECK(now.sent_at == 42);
  CHECK(now.map.at("io") == "files");
  CHECK(design.sketch.sent == "design");
}
