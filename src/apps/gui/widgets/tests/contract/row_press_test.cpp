// A row of a group that is a button from edge to edge (settings_ui.hpp).
#include <doctest/doctest.h>
#include <imgui.h>

#include "kk/gui/settings_ui.hpp"
#include "kk/test/screen.hpp"

using namespace kk;

TEST_CASE("row: one that is a button is pressed wherever it is clicked, the row under it is not") {
  test::Screen screen;
  int first = 0, second = 0;
  const auto page = [&] {
    gui::ui::group_begin("");
    first += gui::ui::row_press("a", {.name = "Claude Code", .icon = gui::Icon::Agent}, gui::Icon::Play, "opens it") ? 1 : 0;
    second += gui::ui::row_press("b", {.name = "Codex"}, gui::Icon::Play, "opens it") ? 1 : 0;
    gui::ui::group_end();
  };
  const float row = ImGui::GetIO().Fonts->Fonts[0]->FontSize * 3.0f;
  screen.click(ImVec2(60, row * 0.5f), 400, page);  // its name
  CHECK(first == 1);
  screen.click(ImVec2(390, row * 0.5f), 400, page);  // its right end
  CHECK(first == 2);
  CHECK(second == 0);
  screen.click(ImVec2(200, row * 1.5f), 400, page);
  CHECK(first == 2);
  CHECK(second == 1);
}
