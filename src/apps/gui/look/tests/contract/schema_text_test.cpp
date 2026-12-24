// The schema has a text of a size of its own: what a human placed at one size of the window's text fits together at any other (T-0001).
#include <doctest/doctest.h>
#include <imgui.h>

#include "kk/gui/theme.hpp"

using doctest::Approx;
namespace theme = kk::gui::theme;

namespace {

// A frame whose text has the size `setting` of the settings on a display of the scale `display`. ImGui draws into memory.
struct Screen {
  Screen(float setting, float display) {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(600, 400);
    theme::apply(display);
    theme::load_fonts(display, "");
    io.FontGlobalScale = setting;
    ImGui::NewFrame();
  }
  ~Screen() {
    ImGui::EndFrame();
    ImGui::DestroyContext();
  }
};

ImVec2 letter(float setting, float display) {
  const Screen s(setting, display);
  return theme::schema_letter();
}

}  // namespace

TEST_CASE("schema text: blocks are measured alike at any size of the window's text and on any display (T-0001)") {
  const ImVec2 usual = letter(1.0f, 1.0f);
  CHECK(usual.x > 6.0f);
  CHECK(usual.x < 10.0f);
  CHECK(usual.y == Approx(21));
  for (const ImVec2 at : {ImVec2(1.5f, 1.0f), ImVec2(1.0f, 2.0f), ImVec2(0.8f, 1.25f)}) {
    const ImVec2 here = letter(at.x, at.y);
    CHECK_MESSAGE(here.x == Approx(usual.x).epsilon(0.01), at.x, " ", at.y);
    CHECK_MESSAGE(here.y == Approx(usual.y).epsilon(0.01), at.x, " ", at.y);
  }
}

TEST_CASE("schema text: all that is drawn in the schema has it, a menu over it the text of the window (T-0001)") {
  const Screen s(1.5f, 2.0f);
  CHECK(theme::text_scale() == Approx(3));
  ImGui::Begin("window");
  CHECK(ImGui::GetFontSize() == Approx(45));
  const float gap = ImGui::GetStyle().ItemSpacing.y;
  {
    const theme::SchemaText schema;
    CHECK(ImGui::GetFontSize() == Approx(15));
    CHECK(ImGui::GetTextLineHeightWithSpacing() == Approx(21));
    CHECK(theme::text_scale() == Approx(3));  // it asks for the window's
    ImGui::PushFont(theme::mono_font());
    CHECK(ImGui::GetFontSize() == Approx(13.5));
    ImGui::PopFont();
    {
      const theme::WindowText menu;
      ImGui::BeginTooltip();
      CHECK(ImGui::GetFontSize() == Approx(45));
      CHECK(ImGui::GetStyle().ItemSpacing.y == Approx(gap));
      ImGui::EndTooltip();
    }
    CHECK(ImGui::GetFontSize() == Approx(15));
  }
  CHECK(ImGui::GetFontSize() == Approx(45));
  CHECK(ImGui::GetStyle().ItemSpacing.y == Approx(gap));
  ImGui::End();
}
