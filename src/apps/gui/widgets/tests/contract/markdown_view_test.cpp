// A document page drawn from Markdown (docs/adr/0040, 0099). ImGui draws into memory, without a window.
#include <doctest/doctest.h>
#include <imgui.h>

#include <string>
#include <vector>

#include "kk/base/markdown.hpp"
#include "kk/gui/markdown_view.hpp"
#include "kk/gui/theme.hpp"

using namespace kk;

namespace {

struct Page {
  explicit Page(const char* markdown) : doc(base::md::parse(markdown)) {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(600, 400);
    gui::theme::load_fonts(1.0f, "");
    ImGui::GetStyle().WindowPadding = ImVec2(0, 0);
    ImGui::GetStyle().WindowBorderSize = 0;
  }
  ~Page() { ImGui::DestroyContext(); }
  // What a click at `at` is on, the page `width` wide.
  std::string click(ImVec2 at, float width) {
    std::string out;
    for (const bool down : {false, false, true, false}) {
      auto& io = ImGui::GetIO();
      io.DeltaTime = 0.02f;
      io.AddMousePosEvent(at.x, at.y);
      io.AddMouseButtonEvent(0, down);
      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(0, 0));
      ImGui::SetNextWindowSize(io.DisplaySize);
      ImGui::Begin("all", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
      if (const auto c = gui::markdown_view("page", doc, {}, 1000, width)) out = c->href;
      ImGui::End();
      ImGui::Render();
    }
    return out;
  }
  static float width(const char* text) {
    ImFont* f = gui::theme::ui_font();
    return f->CalcTextSizeA(f->FontSize, 1e9f, 0.0f, text).x;
  }

  std::vector<base::md::Block> doc;
};

}  // namespace

TEST_CASE("markdown view: a table keeps its words whole and stays in the room there is (ADR 0099)") {
  Page p("| Block | Does | See |\n"
         "|---|---|---|\n"
         "| [performance](a.md) | a sentence of many words that needs several lines | [b](b.md) |\n");
  const float em = gui::theme::ui_font()->FontSize;
  const float pad = em * 0.5f;                      // of a cell, at both sides
  const float row = em * 1.4f + pad;                // the header has one line
  const float line = row + pad * 0.5f + em * 0.7f;  // the first line of the second row
  // 220 wide are too few for all on one line, but enough for every word.
  CHECK(p.click({pad + 2, line}, 220) == "a.md");
  CHECK(p.click({pad + Page::width("performance") - 2, line}, 220) == "a.md");  // its last letter stands in the same line
  CHECK(p.click({220 - pad - Page::width("See") + 2, line}, 220) == "b.md");    // and the last column within the page
}

TEST_CASE("markdown view: a cell stands at the side its column names, also where another cell of it needs several lines (ADR 0099)") {
  Page p("| Block | Frames |\n"
         "|---|--:|\n"
         "| ring | [64](a.md) |\n"
         "| file | as many as it has, read in pieces of a page |\n");
  const float em = gui::theme::ui_font()->FontSize;
  const float pad = em * 0.5f;
  const float line = em * 1.4f + pad + pad * 0.5f + em * 0.7f;
  CHECK(p.click({200 - pad - Page::width("64") * 0.5f, line}, 200) == "a.md");
}
