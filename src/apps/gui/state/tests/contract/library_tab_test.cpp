// The library of ready blocks: its list in the side bar, its page in a tab beside the schema (docs/adr/0103, 0108).
#include <doctest/doctest.h>

#include "kk/gui/settings.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/test/screen.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

struct Window {
  test::Screen screen;  // the look of the window follows its settings
  test::TempDir p;
  gui::GuiSettings settings;
  gui::Worker worker;
  gui::State s;
  explicit Window(const char* lang)
      : worker((test::write(p / "project.ksl", std::string("@project post\nlang    ") + lang + "\n"), p.path()), project::Config{}, [] {}), s(worker, settings, false, p.path(), [] {}) {}
};

}  // namespace

TEST_CASE("state: the button of the library shows its list in the side bar and hides it, the schema stays where it is") {
  Window w("python");
  auto& s = w.s;
  w.settings.show_side = false;
  CHECK_FALSE(s.library_shown());
  s.side_view(gui::SideView::Library);
  CHECK(w.settings.show_side);
  CHECK(s.shown.side == gui::SideView::Library);
  CHECK(s.ask.library_box);  // somebody who opens it types at once
  CHECK(s.library_shown());
  CHECK_FALSE(s.shown.library);
  CHECK(s.ask.editor_tab.empty());
  s.side_view(gui::SideView::Library);
  CHECK_FALSE(w.settings.show_side);
  CHECK_FALSE(s.library_shown());
  s.show_side(gui::SideView::Library);
  s.show_side(gui::SideView::Library);  // asked for from a page: it is never hidden by that
  CHECK(w.settings.show_side);
}

TEST_CASE("state: the page of a block is a tab in front, closed it gives its place to the schema") {
  Window w("python");
  auto& s = w.s;
  s.open_library();
  CHECK(s.shown.library);
  CHECK(s.ask.editor_tab == gui::kLibraryTab);
  s.shown.tab = gui::kLibraryTab;
  CHECK(s.library_shown());  // also while the side bar has something else
  s.ask.editor_tab.clear();
  s.close_library();
  CHECK_FALSE(s.shown.library);
  CHECK(s.ask.editor_tab == gui::kSchemaTab);

  // Closed while a file is in front: that file stays there.
  s.open_library();
  s.shown.tab = "README.md";
  s.ask.editor_tab.clear();
  s.close_library();
  CHECK_FALSE(s.shown.library);
  CHECK(s.ask.editor_tab.empty());
}

TEST_CASE("state: a project of notes builds nothing, there is no library in it") {
  Window w("notes");
  REQUIRE(w.s.notes);
  const auto before = w.s.shown.side;
  w.s.side_view(gui::SideView::Library);
  CHECK(w.s.shown.side == before);
  CHECK_FALSE(w.s.library_shown());
}
