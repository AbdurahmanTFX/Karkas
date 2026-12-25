// The words one chooses between (text_tabs) in a panel of any width (docs/adr/0101).
#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <set>
#include <string>
#include <vector>

#include "kk/gui/anim.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/test/screen.hpp"

using namespace kk;

namespace {

// "Файлы", "Блок", "Условия", "Код": those of the inspector.
const std::vector<gui::ui::TextTab> kTabs = {{"\xD0\xA4\xD0\xB0\xD0\xB9\xD0\xBB\xD1\x8B", 0},
                                             {"\xD0\x91\xD0\xBB\xD0\xBE\xD0\xBA", 0},
                                             {"\xD0\xA3\xD1\x81\xD0\xBB\xD0\xBE\xD0\xB2\xD0\xB8\xD1\x8F", 12},
                                             {"\xD0\x9A\xD0\xBE\xD0\xB4", 0}};

struct Tabs {
  test::Screen screen;
  int chosen = 0;
  float height = 0;

  test::Drawn draw(float width) {
    return screen.frame(width, [this] { page(); });
  }
  // Every word that can be chosen by a click somewhere in the panel.
  std::set<int> reachable(float width) {
    std::set<int> out;
    (void)draw(width);
    for (int y = 8; static_cast<float>(y) < height; y += 14) {
      for (int x = 4; static_cast<float>(x) < width; x += 16) {
        screen.click(ImVec2(static_cast<float>(x), static_cast<float>(y)), width, [this] { page(); });
        out.insert(chosen);
      }
    }
    return out;
  }

 private:
  void page() {
    const float from = ImGui::GetCursorPosY();
    (void)gui::ui::text_tabs("tabs", kTabs, &chosen);
    height = ImGui::GetCursorPosY() - from;
  }
};

}  // namespace

TEST_CASE("tabs: the words stay inside a narrow panel, each of them to be chosen") {
  for (const float width : {600.0f, 260.0f, 190.0f, 110.0f, 60.0f}) {
    CAPTURE(width);
    Tabs t;
    const auto drawn = t.draw(width);
    REQUIRE_FALSE(drawn.empty());
    CHECK(drawn.max.x <= width);
    CHECK(drawn.max.y <= t.height);
    CHECK(t.reachable(width) == std::set<int>{0, 1, 2, 3});
  }
}

TEST_CASE("tabs: where there is room they stand in one row, as far apart as ever") {
  Tabs t;
  (void)t.draw(600);
  const float one = t.height;
  (void)t.draw(230);  // nearer to each other, still one row
  CHECK(t.height == one);
  (void)t.draw(110);
  CHECK(t.height > one * 1.5f);
}

TEST_CASE("tabs: in a tab bar of ImGui the chosen tab has a line under it, wherever it is scrolled to") {
  const std::vector<std::string> names = {"Schema", "Library", "main.py", "a file with a long name.py"};
  for (const float width : {600.0f, 210.0f}) {
    test::Screen screen;
    std::array<ImVec2, 4> at;  // from left to right
    float bottom = 0;
    const auto page = [&](std::size_t chosen) {
      gui::anim::begin_frame(false);  // the line is where it goes to
      REQUIRE(ImGui::BeginTabBar("bar", ImGuiTabBarFlags_FittingPolicyScroll));
      for (std::size_t i = 0; i < names.size(); ++i) {
        const auto lead = i == 0 ? ImGuiTabItemFlags_Leading : ImGuiTabItemFlags_None;
        const bool on = ImGui::BeginTabItem(names[i].c_str(), nullptr, lead | (i == chosen ? ImGuiTabItemFlags_SetSelected : 0));
        at[i] = ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().x);
        bottom = ImGui::GetItemRectMax().y;
        if (on) ImGui::EndTabItem();
      }
      const auto* bar = ImGui::GetCurrentTabBar();
      ImGui::EndTabBar();
      gui::ui::tab_line(ImGui::GetWindowDrawList(), *bar, ImGui::GetID("line"));
    };
    for (std::size_t chosen = 0; chosen < names.size(); ++chosen) {
      CAPTURE(width);
      CAPTURE(names[chosen]);
      for (int i = 0; i < 60; ++i) (void)screen.frame(width, [&] { page(chosen); });
      test::Drawn line;
      for (const auto* list : ImGui::GetDrawData()->CmdLists) {
        for (const auto& v : list->VtxBuffer) {
          if ((v.col & ~IM_COL32_A_MASK) == (gui::theme::kAccentSoft & ~IM_COL32_A_MASK)) line.add(v.pos);
        }
      }
      REQUIRE_FALSE(line.empty());
      CHECK(line.min.x >= at[chosen].x);
      CHECK(line.max.x <= at[chosen].y);
      CHECK(line.max.x - line.min.x > (at[chosen].y - at[chosen].x) * 0.5f);
      CHECK(line.max.y <= bottom + 1.5f);
      CHECK(line.min.y >= bottom - 4);
    }
  }
}
