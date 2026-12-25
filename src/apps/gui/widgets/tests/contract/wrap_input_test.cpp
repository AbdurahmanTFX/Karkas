// The message box of the chat (docs/adr/0071).
#include <doctest/doctest.h>
#include <imgui.h>

#include <string>

#include "kk/gui/wrap_input.hpp"
#include "kk/test/screen.hpp"

using namespace kk;

namespace {

// "Спросите, обсудите или скажите, что сделать"
const char* const kHint =
    "\xD0\xA1\xD0\xBF\xD1\x80\xD0\xBE\xD1\x81\xD0\xB8\xD1\x82\xD0\xB5, \xD0\xBE\xD0\xB1\xD1\x81\xD1\x83\xD0\xB4\xD0\xB8\xD1\x82\xD0\xB5 "
    "\xD0\xB8\xD0\xBB\xD0\xB8 \xD1\x81\xD0\xBA\xD0\xB0\xD0\xB6\xD0\xB8\xD1\x82\xD0\xB5, \xD1\x87\xD1\x82\xD0\xBE "
    "\xD1\x81\xD0\xB4\xD0\xB5\xD0\xBB\xD0\xB0\xD1\x82\xD1\x8C";

}  // namespace

TEST_CASE("message box: its hint stays inside the field, however narrow the panel is") {
  test::Screen screen;
  gui::ui::WrapInput input;
  for (const float width : {700.0f, 300.0f, 190.0f, 110.0f}) {
    CAPTURE(width);
    float height = 0;
    const auto drawn = screen.frame(900, [&] {
      (void)input.draw("##msg", width, 9, kHint);
      height = input.height(width, 9, kHint);
    });
    REQUIRE_FALSE(drawn.empty());  // there are letters
    CHECK(drawn.max.x <= width);
    CHECK(drawn.max.y <= height);
  }
}

TEST_CASE("message box: it is as high as its hint needs, and does not jump at the first letter") {
  test::Screen screen;
  gui::ui::WrapInput input;
  (void)screen.frame(900, [&] {
    const float one = input.height(700, 9, kHint);
    const float narrow = input.height(190, 9, kHint);
    CHECK(narrow > one + ImGui::GetFontSize() * 0.9f);  // two lines at least
    input.set("a");
    CHECK(input.height(190, 9, kHint) == narrow);
    CHECK(input.height(700, 9, kHint) == one);
    // Three lines at most: the panel is for the conversation.
    const std::string long_hint = std::string(kHint) + " " + kHint + " " + kHint;
    input.set("");
    CHECK(input.height(110, 9, long_hint.c_str()) <= one + ImGui::GetFontSize() * 2.1f);
  });
}
