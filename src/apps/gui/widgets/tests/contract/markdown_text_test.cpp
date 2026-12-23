// Text with several looks that the mouse selects, and Markdown made of it (docs/adr/0098). ImGui draws into memory, without a window.
#include <doctest/doctest.h>
#include <imgui.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/gui/markdown_text.hpp"
#include "kk/gui/selectable.hpp"

using namespace kk::gui;
using Strings = std::vector<std::string>;

namespace {

struct Screen {
  ImFont* small = nullptr;
  ImFont* large = nullptr;  // twice as wide
  Screen() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(400, 400);
    ImFontConfig a;
    a.SizePixels = 13;
    small = io.Fonts->AddFontDefault(&a);  // 7 pixels a letter
    ImFontConfig b;
    b.SizePixels = 26;
    large = io.Fonts->AddFontDefault(&b);
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
  }
  ~Screen() { ImGui::DestroyContext(); }
  // A frame with the mouse at `m`: what is drawn, in a window over everything.
  template <class F>
  void frame(ImVec2 m, bool down, F draw) {
    auto& io = ImGui::GetIO();
    io.DeltaTime = 0.02f;
    io.AddMousePosEvent(m.x, m.y);
    io.AddMouseButtonEvent(0, down);
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("all", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
    draw();
    ImGui::End();
    ImGui::Render();
  }
};

Strings lines(std::string_view text, const std::vector<std::pair<std::size_t, std::size_t>>& at) {
  Strings out;
  for (const auto& [b, e] : at) out.emplace_back(text.substr(b, e - b));
  return out;
}

constexpr const char* kAnswer =
    "It is **done**, see [the ring](src/ring.cpp#L7).\n"
    "\n"
    "- first *thing*\n"
    "- second\n"
    "\n"
    "```cpp\n"
    "int a = 1;\n"
    "  int b;\n"
    "```\n";

}  // namespace

TEST_CASE("text to select: words in a wider font take the room they need") {
  Screen s;
  const std::string text = "aaaa bbbb cccc";
  CHECK(lines(text, ui::wrap_lines(text, s.small, 13, 70)) == Strings{"aaaa bbbb", "cccc"});
  const std::vector<ui::TextSpan> wide = {{.at = 5, .font = s.large}, {.at = 9}};
  CHECK(lines(text, ui::wrap_lines(text, s.small, 13, 70, &wide)) == Strings{"aaaa", "bbbb", "cccc"});
  CHECK(lines(text, ui::wrap_lines(text, s.small, 13, 95, &wide)) == Strings{"aaaa bbbb", "cccc"});
  // One word wider than the line: as much of it as fits, letters whole; the line breaks of the text stay.
  const std::string word = "\xD0\xBC\xD0\xB8\xD1\x80\xD0\xBC\xD0\xB8\n\nx";
  const std::vector<ui::TextSpan> all = {{.at = 0, .font = s.large}};
  CHECK(lines(word, ui::wrap_lines(word, s.small, 13, 30, &all)) == Strings{"\xD0\xBC\xD0\xB8", "\xD1\x80\xD0\xBC", "\xD0\xB8", "", "x"});
}

TEST_CASE("markdown text: the words without their markup, their looks and links by place") {
  const auto p = ui::md_pieces(kAnswer);
  REQUIRE(p.size() == 4);
  CHECK(p[0].text == "It is done, see the ring.");
  REQUIRE(p[0].links.size() == 1);
  CHECK(p[0].text.substr(p[0].links[0].begin, p[0].links[0].end - p[0].links[0].begin) == "the ring");
  CHECK(p[0].links[0].href == "src/ring.cpp#L7");
  REQUIRE(p[0].spans.size() == 5);
  CHECK(p[0].spans[1].at == 6);  // "done"
  CHECK(p[0].spans[3].at == 16);  // "the ring"
  CHECK(p[1].text == "first thing");
  CHECK(p[2].text == "second");
  CHECK(p[3].text == "int a = 1;\n  int b;");
  CHECK(p[3].block.lang == "cpp");
  CHECK(ui::md_pieces("").empty());
}

TEST_CASE("markdown text: a selection goes over the blocks, a link is clicked, not dragged over") {
  Screen s;
  const auto pieces = ui::md_pieces(kAnswer);
  ui::TextSelect sel;
  std::string clicked;
  float bottom = 0;
  auto frame = [&](ImVec2 m, bool down) {
    s.frame(m, down, [&] {
      sel.begin();
      if (auto href = ui::markdown_text(sel, "answer", pieces, 300); !href.empty()) clicked = href;
      bottom = ImGui::GetCursorScreenPos().y;
      sel.end();
    });
    return ImGui::GetMouseCursor();
  };
  frame({399, 399}, false);
  frame({399, 399}, false);
  REQUIRE(bottom > 60);
  // The hand shows where the link is.
  std::optional<ImVec2> link;
  for (float x = 8; x < 300 && !link; x += 3) {
    frame({x, 16}, false);
    if (frame({x, 16}, false) == ImGuiMouseCursor_Hand) link = ImVec2(x + 2, 16);
  }
  REQUIRE(link);
  CHECK(link->x > 16.0F * 7);
  CHECK(clicked.empty());
  frame(*link, true);
  frame(*link, false);
  frame(*link, false);
  CHECK(clicked == "src/ring.cpp#L7");
  CHECK_FALSE(sel.has_selection());

  // From the first word to the end of the code.
  clicked.clear();
  frame({9, 16}, false);
  frame({9, 16}, true);
  frame({200, 60}, true);
  frame({299, bottom - 1}, true);
  frame({299, bottom - 1}, false);
  frame({399, 399}, false);
  CHECK(sel.selected() == "It is done, see the ring.\nfirst thing\nsecond\nint a = 1;\n  int b;");
  // A drag that ends on the link selects and opens nothing.
  frame({9, 16}, true);
  frame(*link, true);
  frame(*link, false);
  frame(*link, false);
  CHECK(sel.has_selection());
  CHECK(clicked.empty());
}
