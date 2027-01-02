// What the AI of the user is at (docs/adr/0123), and the button that opens its chat (docs/adr/0130).
#include <doctest/doctest.h>
#include <imgui.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <thread>

#include "kk/analysis/snapshot.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/ai_link.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/task_panel.hpp"
#include "kk/gui/tiles.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/test/screen.hpp"
#include "kk/test/support.hpp"

using namespace kk;

#ifndef _WIN32
namespace {

struct Window {
  test::Screen screen;
  test::TempDir d{"task_panel"};
  test::Env home{"HOME", (d / "home").string()}, config{"XDG_CONFIG_HOME", (d / "config").string()}, data{"XDG_DATA_HOME", (d / "data").string()};
  test::Env path{"PATH", (d / "bin").string() + ":/usr/bin:/bin"}, terminal{"TERMINAL", (d / "bin/term").string()}, shell{"SHELL", "/bin/true"};
  gui::GuiSettings settings;
  gui::Worker worker;
  gui::State s;
  gui::AiLink ai;
  gui::Tiles tiles;
  gui::TaskPanel panel;
  gui::Model model;
  static std::filesystem::path made(const test::TempDir& d, bool connected) {
    gui::set_lang(gui::Lang::En);
    test::write(d / "bin/term", "#!/bin/sh\nshift\nexec \"$@\"\n");
    test::write(d / "bin/claude", "#!/bin/sh\npwd > told.tmp\nmv told.tmp told\n");
    for (const char* f : {"term", "claude"}) std::filesystem::permissions(d / "bin" / f, std::filesystem::perms::owner_all);
    test::write(d / "p/project.ksl", "@project p\nlang    python\n");
    if (connected) test::write(d / "p/.mcp.json", R"({"mcpServers": {"karkas": {"command": "/bin/sh", "args": ["mcp"]}}})");
    return d / "p";
  }
  explicit Window(bool connected = true)
      : worker(made(d, connected), project::Config{}, [] {}), s(worker, settings, false, d / "p", [] {}), ai(s), tiles(s), panel(s, ai, tiles, "/bin/true") {
    model.snap = std::make_shared<const analysis::Snapshot>();
    for (int i = 0; i < 500 && !ai.scanned(); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      ai.poll_scan();
    }
    REQUIRE(ai.scanned());
  }
  void draw() { panel.draw(model, false); }
  std::string words() {
    (void)screen.frame(420, [this] { draw(); });  // its height comes from the frame before
    return screen.seen(420, [this] { draw(); });
  }
};

}  // namespace

TEST_CASE("task panel: a click on the AI opens its chat in the project") {
  Window w;
  CHECK(base::contains(w.words(), "Claude Code"));
  w.screen.click(w.screen.place("Claude Code"), 420, [&] { w.draw(); });
  CHECK(w.ai.said().text == "Opened: Claude Code");
  for (int i = 0; i < 500 && !std::filesystem::exists(w.d / "p/told"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  CHECK(std::filesystem::equivalent(base::trim(test::read(w.d / "p/told")), w.d / "p"));
  CHECK(base::contains(w.words(), "Opened: Claude Code"));
}

TEST_CASE("task panel: an AI that is not connected is offered to be") {
  Window w(false);
  const auto words = w.words();
  CHECK(base::contains(words, "Claude Code"));
  CHECK(base::contains(words, "not connected"));
  CHECK(base::contains(words, "Connect"));
}

TEST_CASE("task panel: it says what it shows and explains nothing at length") {
  Window w;
  for (const auto lang : {gui::Lang::En, gui::Lang::Ru}) {
    gui::set_lang(lang);
    std::size_t letters = 0;
    for (const unsigned char c : w.words()) letters += (c & 0xC0) != 0x80 && c > ' ' ? 1 : 0;
    CHECK(letters < 260);
  }
  gui::set_lang(gui::Lang::En);
}
#endif
