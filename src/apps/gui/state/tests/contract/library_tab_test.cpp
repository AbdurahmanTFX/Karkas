// The tab of the library beside the schema (docs/adr/0103): what its button does.
#include <doctest/doctest.h>

#include "kk/gui/settings.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("state: the button of the library opens its tab, brings it to the front, closes it when it is there") {
  const test::TempDir p;
  test::write(p / "project.ksl", "@project post\nlang    python\n");
  gui::GuiSettings settings;
  gui::Worker worker(p.path(), project::Config{}, [] {});
  gui::State s(worker, settings, false, p.path(), [] {});
  s.toggle_library();
  CHECK(s.shown.library);
  CHECK(s.ask.editor_tab == gui::kLibraryTab);
  CHECK(s.ask.library_box);  // somebody who opens it types at once

  s.shown.tab = "README.md";  // a file was opened over it
  s.ask.editor_tab.clear();
  s.toggle_library();
  CHECK(s.shown.library);
  CHECK(s.ask.editor_tab == gui::kLibraryTab);

  s.shown.tab = gui::kLibraryTab;
  s.toggle_library();
  CHECK_FALSE(s.shown.library);
  CHECK(s.ask.editor_tab == gui::kSchemaTab);

  // Closed while a file is in front: that file stays there.
  s.toggle_library();
  s.shown.tab = "README.md";
  s.ask.editor_tab.clear();
  s.close_library();
  CHECK_FALSE(s.shown.library);
  CHECK(s.ask.editor_tab.empty());
}

TEST_CASE("state: a project of notes builds nothing, there is no library in it") {
  const test::TempDir p;
  test::write(p / "project.ksl", "@project thoughts\nlang    notes\n");
  gui::GuiSettings settings;
  gui::Worker worker(p.path(), project::Config{}, [] {});
  gui::State s(worker, settings, false, p.path(), [] {});
  REQUIRE(s.notes);
  s.toggle_library();
  CHECK_FALSE(s.shown.library);
}
