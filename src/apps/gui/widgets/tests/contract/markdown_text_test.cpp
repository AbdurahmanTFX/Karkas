// Text with several looks that the mouse selects, and Markdown made of it (docs/adr/0098). ImGui draws into memory, without a window.
#include <doctest/doctest.h>
#include <imgui.h>

#include <cfloat>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/gui/markdown_text.hpp"
#include "kk/gui/selectable.hpp"
#include "kk/gui/theme.hpp"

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
    theme::load_fonts(1.0F, "");  // bold words and code: those of an earlier test went with its context
    io.FontDefault = small;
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

// How much wider a bold word of four letters is than a plain one.
float bold_more(const char* word) {
  ImFont* bold = theme::md_font(true, false);
  return bold->CalcTextSizeA(bold->FontSize, FLT_MAX, 0.0F, word).x - 4 * 7;
}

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
  REQUIRE(bottom > 60.0F);
  // The hand shows where the link is.
  std::optional<ImVec2> link;
  for (float x = 8; x < 300 && !link; x += 3) {
    frame({x, 16}, false);
    if (frame({x, 16}, false) == ImGuiMouseCursor_Hand) link = ImVec2(x + 2, 16);
  }
  REQUIRE(link);
  CHECK(link->x > 16.0F * 7 + bold_more("done"));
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

TEST_CASE("markdown text: a selection goes through a table cell by cell and keeps its columns (ADR 0099)") {
  Screen s;
  ImGui::GetIO().MouseDoubleClickTime = 0;  // each press is the first one
  const auto pieces = ui::md_pieces(
      "Before.\n"
      "\n"
      "| Name | Size |\n"
      "|---|--:|\n"
      "| [the ring](src/ring.cpp) | 64 |\n"
      "| pool | |\n"
      "\n"
      "After.\n");
  REQUIRE(pieces.size() == 3);
  REQUIRE(pieces[1].rows.size() == 3);
  CHECK(pieces[1].rows[1][0].text == "the ring");
  CHECK(pieces[1].rows[1][0].links.size() == 1);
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
  };
  auto drag = [&](ImVec2 from, ImVec2 to) {
    frame(from, false);
    frame(from, true);
    frame(to, true);
    frame(to, false);
    frame({399, 399}, false);
    return sel.selected();
  };
  frame({399, 399}, false);
  frame({399, 399}, false);
  const ImVec2 first(9, 16);
  const float more = bold_more("Size");  // the numbers end below the end of their head
  const std::string upto = "Before.\nName\tSize\nthe ring";
  CHECK(drag(first, {299, bottom - 1}) == upto + "\t64\npool\t\nAfter.");
  // The rows by what a drag into their first cell takes.
  float ring = 0;
  float pool = 0;
  for (float y = 16; y < bottom; y += 2) {
    const auto got = drag(first, {36, y});
    if (ring == 0 && got.starts_with("Before.\nName\tSize\nth")) ring = y + 4;
    if (pool == 0 && got.starts_with(upto + "\t64\npo")) pool = y + 4;
  }
  REQUIRE(ring > 0.0F);
  REQUIRE(pool > ring);
  // Beside each other: the cell under the mouse ends it, not the last one of the row.
  CHECK(upto.starts_with(drag(first, {36, ring})));
  CHECK(drag(first, {84 + more, ring}) == upto);  // before the number, which is on the right
  CHECK(drag(first, {118 + more, ring}) == upto + "\t64");
  CHECK(drag({109 + more, ring}, {118 + more, ring}) == "4");
  // A drag begins anywhere in a cell; an empty one keeps its place.
  CHECK(drag({96 + more, ring}, {110 + more, pool}) == "64\npool\t");
  CHECK(drag({118 + more, pool}, {45, ring}) == "ring\t64\npool\t");
  CHECK(clicked.empty());
  // The links work as in a sentence: on the words, not beside them.
  frame({11, ring}, false);
  frame({11, ring}, false);
  frame({11, ring}, true);
  frame({11, ring}, false);
  frame({11, ring}, false);
  CHECK(clicked.empty());
  frame({20, ring}, false);
  frame({20, ring}, false);
  frame({20, ring}, true);
  frame({20, ring}, false);
  frame({20, ring}, false);
  CHECK(clicked == "src/ring.cpp");
  CHECK_FALSE(sel.has_selection());
}

TEST_CASE("markdown text: a table keeps its words whole and stays in the room there is (ADR 0099)") {
  Screen s;
  ImGui::GetIO().MouseDoubleClickTime = 0;
  const auto pieces = ui::md_pieces(
      "| Block | Does | KB |\n"
      "|---|---|--:|\n"
      "| `performance` | a sentence of many words that needs several lines | 64 |\n");
  ui::TextSelect sel;
  auto frame = [&](ImVec2 m, bool down) {
    s.frame(m, down, [&] {
      sel.begin();
      (void)ui::markdown_text(sel, "answer", pieces, 200);
      sel.end();
    });
  };
  auto drag = [&](ImVec2 from, ImVec2 to) {
    frame(from, false);
    frame(from, true);
    frame(to, true);
    frame(to, false);
    frame({399, 399}, false);
    return sel.selected();
  };
  frame({399, 399}, false);
  // The first line of the second row: 200 wide are too few for all on one line, but enough for every word.
  constexpr float kRow = 48;
  CHECK(drag({9, kRow}, {98, kRow}) == "performance");
  CHECK(drag({181, kRow}, {207, kRow}) == "64");
}
