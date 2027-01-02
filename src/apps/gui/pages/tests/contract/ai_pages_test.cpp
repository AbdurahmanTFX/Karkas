// The pages of the AIs in the settings of a project: who does the work, and which AIs are offered (docs/adr/0123, 0128).
#include <doctest/doctest.h>

#include <chrono>
#include <string>
#include <thread>

#include "kk/base/text.hpp"
#include "kk/gui/ai_link.hpp"
#include "kk/gui/ai_pages.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/library_account.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/settings_window.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/test/screen.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

struct Window {
  test::Screen screen{ImVec2(900, 700)};
  test::TempDir d{"ai_pages"};
  test::Env home{"HOME", (d / "home").string()}, config{"XDG_CONFIG_HOME", (d / "config").string()}, key{"DEEPSEEK_API_KEY", "a key that lies about"};
  gui::GuiSettings settings;
  gui::Worker worker;
  gui::State s;
  gui::AiLink ai;
  gui::AiPages pages;
  explicit Window(const std::string& toml, gui::SettingsPage page)
      : worker((gui::set_lang(gui::Lang::En), test::write(d / "p/project.ksl", "@project p\nlang    python\n"), test::write(d / "p/karkas.toml", toml), d / "p"), project::Config{}, [] {}),
        s(worker, settings, false, d / "p", [] {}), ai(s), pages(s, ai) {
    s.shown.page = page;
  }
  void draw() {
    ai.poll_scan();
    pages.draw(nullptr);
    if (pages.editing()) pages.draw_form();
  }
  std::string words() {
    return screen.seen(880, [this] { draw(); });
  }
  void settings_window() {
    gui::LibraryAccount account(s, [] { return std::string(); }, "karkas", d / "account.json");
    gui::SettingsWindow window(s, ai, pages, account);
    s.open_settings(true, s.shown.page);
    (void)screen.frame(880, [&] { window.draw(nullptr); });
  }
  void wait() {
    for (int i = 0; i < 300 && !ai.scanned(); ++i) {
      (void)words();
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    REQUIRE(ai.scanned());
  }
};

const char* const kModels = "[models.strong]\nprovider = \"anthropic\"\nmodel = \"claude-opus-5-5\"\n";

}  // namespace

TEST_CASE("pages: nobody is asked who does the work, and no page of agents is offered (ADR 0128)") {
  for (const char* mode : {"tool", "api", "mcp"}) {
    Window w("[agents]\nmode = \"" + std::string(mode) + "\"\n" + kModels, gui::SettingsPage::AiConnect);
    w.wait();
    const auto words = w.words();
    CAPTURE(words);
    CHECK(w.ai.cfg().tool());
    for (const char* gone : {"Who does the work", "Agents", "In this project", "DeepSeek", "strong"}) CHECK_MESSAGE(!base::contains(words, gone), mode, ": ", gone);
    CHECK(base::contains(words, "On this computer"));
    CHECK(base::contains(words, ".mcp.json"));  // for a client set up by hand
    CHECK(w.ai.found().apis.empty());
  }
}

TEST_CASE("pages: the windows of the settings hold no page of the agents, an open one gives way to the connections") {
  Window w("[agents]\nmode = \"mcp\"\n", gui::SettingsPage::AiMcp);
  w.settings_window();
  CHECK(w.s.shown.page == gui::SettingsPage::AiConnect);
}

TEST_CASE("pages: each block can be given to one of the connected AIs, and nothing else is asked there (ADR 0131)") {
  {
    Window none("", gui::SettingsPage::AiWho);
    none.wait();
    CHECK(base::contains(none.words(), "No AI connected yet"));
  }

  Window w(std::string(kModels) + "[blocks]\nshop = \"claude:sonnet\"\n[effort.blocks]\nshop = \"high\"\n[levels]\n1 = \"strong\"\n", gui::SettingsPage::AiWho);
  w.wait();
  const auto words = w.words();
  CAPTURE(words);
  CHECK(base::contains(words, "shop"));
  CHECK(base::contains(words, "Claude Code"));
  for (const char* gone : {"By role", "By level", "Level 1", "strong", "Architect"}) CHECK_MESSAGE(!base::contains(words, gone), gone);
}
