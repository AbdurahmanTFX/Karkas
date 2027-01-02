// The lists one chooses from (choice.hpp).
#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <string>
#include <vector>

#include "kk/gui/choice.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/test/choosing.hpp"
#include "kk/test/screen.hpp"

using namespace kk;
using Words = std::vector<std::string>;

namespace {
const gui::ui::Options kLanguages = {{"cpp", "C/C++"}, {"python", "Python"}, {"rust", "Rust"}, {"html", "HTML"}};
}

TEST_CASE("choice: a list of several adds what is clicked behind the others, takes it out again and stays open") {
  test::Screen screen;
  gui::set_lang(gui::Lang::En);
  Words chosen = {"python"};
  int changes = 0;
  const auto page = [&] { changes += gui::ui::choices("languages", "Language", &chosen, kLanguages) ? 1 : 0; };
  test::open_list(screen, ImVec2(20, 10), page);
  CHECK(changes == 0);
  test::pick_found(screen, "rus", page);
  CHECK(chosen == Words{"python", "rust"});
  CHECK(changes == 1);
  CHECK_FALSE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
  test::pick_found(screen, "", page);  // the field keeps "rus": the same row again
  CHECK(chosen == Words{"python"});
  CHECK(changes == 2);
}

TEST_CASE("choice: a list of one says that something was picked, also when it is the one it had") {
  test::Screen screen;
  std::string chosen = "cpp";
  int picked = 0;
  const auto page = [&] { picked += gui::ui::choice("one", "Build", nullptr, &chosen, kLanguages) ? 1 : 0; };
  test::open_list(screen, ImVec2(20, 10), page);
  test::pick_row(screen, 2, page);
  CHECK(chosen == "rust");
  CHECK(picked == 1);
  CHECK(ImGui::GetCurrentContext()->OpenPopupStack.empty());  // one is enough
  test::open_list(screen, ImVec2(20, 10), page);
  test::pick_row(screen, 2, page);
  CHECK(chosen == "rust");
  CHECK(picked == 2);
}

TEST_CASE("choice: a name with a sign of its own is shown whole") {
  test::Screen screen;
  std::string chosen = "csharp";
  const auto page = [&] { (void)gui::ui::choice("one", "Language", "By the code", &chosen, {{"csharp", "C#"}, {"fsharp", "F#"}}); };
  test::open_list(screen, ImVec2(20, 10), page);
  const auto seen = screen.seen(880, page);
  CHECK_MESSAGE(seen.find("F#") != std::string::npos, seen);
}
