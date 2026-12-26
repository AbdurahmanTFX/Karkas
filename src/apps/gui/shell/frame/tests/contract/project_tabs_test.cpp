// The strip of the open projects (project_tabs.hpp, docs/adr/0111).
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "kk/gui/project_tabs.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/test/screen.hpp"

using namespace kk;
using gui::ProjectTab, gui::TabAct;

namespace {

struct Strip {
  test::Screen screen;
  gui::ProjectTabs strip;
  std::vector<ProjectTab> tabs;
  std::size_t shown = 0;

  std::optional<TabAct> last;  // what was asked for in one of the frames
  void frame() {
    (void)screen.frame(900, [&] {
      if (auto act = strip.draw(tabs, shown)) last = act;
    });
  }
  [[nodiscard]] static bool there() {
    const auto* w = ImGui::FindWindowByName("##projects");
    return w != nullptr && w->Active;
  }
  void click(ImVec2 at) {
    last.reset();
    screen.click(at, 900, [&] {
      if (auto act = strip.draw(tabs, shown)) last = act;
    });
  }
};

float ui_plus() { return gui::ui::icon_button_width(gui::Icon::Plus, nullptr) + 8; }

ProjectTab tab(const std::string& name, bool busy = false) { return {.id = "/" + name, .name = name, .tip = "/" + name, .busy = busy}; }

}  // namespace

TEST_CASE("projects: a project that is opened gets the place it is shown by, however many there are") {
  struct Open {
    std::string name;
    [[nodiscard]] std::string id() const { return name; }
  };
  std::vector<Open> open;
  for (int i = 0; i < 40; ++i) {  // the vector moves in memory on the way
    const auto name = std::to_string(i);
    const auto at = gui::put_tab(open, Open{name}, "");
    REQUIRE(at < open.size());
    CHECK(open[at].name == name);
    CHECK(at == open.size() - 1);
  }
  CHECK(gui::put_tab(open, Open{"a block of 3"}, "3") == 4);
  CHECK(open[4].name == "a block of 3");
  CHECK(open[5].name == "4");
  const auto last = gui::put_tab(open, Open{"of one that is closed"}, "gone");
  CHECK(last == open.size() - 1);
}

TEST_CASE("projects: one project needs no strip, a second one brings it, a click on a tab shows it") {
  Strip s;
  s.tabs = {tab("one")};
  s.frame();
  CHECK_FALSE(s.there());
  s.tabs.push_back(tab("two"));
  s.frame();
  s.frame();
  REQUIRE(s.there());
  const float fs = ImGui::GetFontSize();
  s.click(ImVec2(fs * 0.4f + fs * 15 + fs * 5, fs));  // the second: a tab is as wide as fifteen letters are high
  REQUIRE(s.last);
  CHECK(s.last->kind == TabAct::Show);
  CHECK(s.last->at == 1);
  s.click(ImVec2(fs * 5, fs));  // the one that is shown
  CHECK_FALSE(s.last);
}

TEST_CASE("projects: the cross closes its own tab, the one in front and one that is not") {
  Strip s;
  s.tabs = {tab("one"), tab("two"), tab("three")};
  s.shown = 1;
  s.frame();
  s.frame();
  const float fs = ImGui::GetFontSize(), wide = std::floor(std::min((900 - fs * 0.4f - ui_plus()) / 3, fs * 15));
  for (std::size_t i = 0; i < 3; ++i) {
    CAPTURE(i);
    s.click(ImVec2(std::round(fs * 0.4f) + wide * static_cast<float>(i + 1) - fs, fs * 1.1f));
    REQUIRE(s.last);
    CHECK(s.last->kind == TabAct::Close);
    CHECK(s.last->at == i);
  }
}

TEST_CASE("projects: a tab that is at work is asked about before it closes, another closes at once") {
  Strip s;
  s.tabs = {tab("one"), tab("two", true)};
  s.frame();
  s.strip.close("/one");
  s.frame();
  REQUIRE(s.last);
  CHECK(s.last->kind == TabAct::Close);
  CHECK(s.last->at == 0);
  s.last.reset();
  s.strip.close("/two");
  s.frame();
  s.frame();
  CHECK_FALSE(s.last);
  CHECK(ImGui::GetTopMostPopupModal() != nullptr);
  s.tabs.pop_back();  // it closed in another way
  s.last.reset();
  s.frame();
  CHECK_FALSE(s.last);
}
