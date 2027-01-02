// The page where the language, the build and the commands of a project are chosen (build_page.hpp, docs/adr/0129).
#include <doctest/doctest.h>

#include <string>

#include "kk/base/text.hpp"
#include "kk/gui/ai_link.hpp"
#include "kk/gui/ai_pages.hpp"
#include "kk/gui/build_page.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/library_account.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/settings_window.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/choosing.hpp"
#include "kk/test/screen.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

struct Page {
  test::Screen screen{ImVec2(900, 700)};
  test::TempDir d{"build_page"};
  test::Env home{"HOME", (d / "home").string()}, config{"XDG_CONFIG_HOME", (d / "config").string()};
  gui::GuiSettings settings;
  gui::Worker worker;
  gui::State s;
  gui::AiLink ai;
  gui::BuildPage page;
  gui::ProjectInfo info;
  explicit Page(const std::string& card)
      : worker((gui::set_lang(gui::Lang::En), test::write(d / "p/project.ksl", card), d / "p"), project::Config{}, [] {}), s(worker, settings, false, d / "p", [] {}), ai(s),
        page(s, ai), info(gui::read_project_info(d / "p")) {}
  std::string words() {
    return screen.seen(880, [this] { page.draw(info); });
  }
  [[nodiscard]] project::Project card() const { return project::load_schema(d / "p")->project; }
  [[nodiscard]] project::Config cfg() const { return *project::load_config(d / "p"); }
};

}  // namespace

TEST_CASE("build page: a project of another language hears nothing of CMake, one of C++ sees its rows") {
  const auto words = [](const std::string& card) { return Page(card).words(); };
  const auto py = words("@project p\nlang    python\n");
  CAPTURE(py);
  CHECK(base::contains(py, "Test command"));
  CHECK(base::contains(py, "pytest"));
  CHECK_FALSE(base::contains(py, "CMake"));
  CHECK(base::contains(words("@project p\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n"), "CMake arguments"));
  CHECK_FALSE(base::contains(words("@project p\nlang    cpp\nbuild   make\nstd     c++20\ntest    doctest\n"), "CMake"));
}

TEST_CASE("build page: the language and the build are chosen from the lists, and their commands come with them") {
  Page p("@project p\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  const auto draw = [&] { p.page.draw(p.info); };
  const ImVec2 language(20, 10);
  test::open_list(p.screen, language, draw);
  test::pick_found(p.screen, "rust", draw);
  CHECK(p.card().lang.value == "rust");
  CHECK(p.cfg().test_command == "cargo test");
  CHECK(p.info.build == "cargo");
  const auto words = p.words();
  CAPTURE(words);
  CHECK(base::contains(words, "There is no Cargo.toml in the project yet."));

  // The list beside it: another build of this language, Make.
  test::open_list(p.screen, p.screen.place("Cargo"), draw);
  test::pick_row(p.screen, 1, draw);
  CHECK(p.card().build.value == "make");
  CHECK(p.cfg().test_command == "make test");
  CHECK(p.card().lang.value == "rust");
}

TEST_CASE("build page: Escape closes the open list and not the window it is in, a second one closes that") {
  Page p("@project p\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;  // as the window of Karkas has it
  gui::AiPages ai_pages(p.s, p.ai);
  gui::LibraryAccount account(p.s, [] { return std::string(); }, "karkas", p.d / "account.json");
  gui::SettingsWindow window(p.s, p.ai, ai_pages, account);
  p.s.open_settings(true, gui::SettingsPage::ProjectBuild);
  const auto draw = [&] { window.draw(nullptr); };
  const auto escape = [&] {
    for (const bool down : {true, false}) {
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, down);
      (void)p.screen.frame(880, draw);
    }
  };
  for (int i = 0; i < 3; ++i) (void)p.screen.seen(880, draw);
  for (const auto* name : {"C/C++", "CMake"}) {  // with a field to search in, and without
    CAPTURE(name);
    (void)p.screen.seen(880, draw);
    p.screen.click(p.screen.place(name), 880, draw);
    (void)p.screen.frame(880, draw);
    REQUIRE_FALSE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
    escape();
    CHECK(ImGui::GetCurrentContext()->OpenPopupStack.empty());
    REQUIRE(p.s.shown.settings);
  }
  escape();
  CHECK_FALSE(p.s.shown.settings);
}
