// The AIs of the user in the window: which of them a block can have, and the chat of one opened there (docs/adr/0130, 0131).
#include <doctest/doctest.h>
#include <imgui.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <thread>

#include "kk/base/text.hpp"
#include "kk/gui/ai_link.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/block_ai.hpp"
#include "kk/project/config.hpp"
#include "kk/test/screen.hpp"
#include "kk/test/support.hpp"

using namespace kk;

#ifndef _WIN32
namespace {

// A computer with two AIs, one of them connected to the project, and a terminal that runs what it is given.
struct Window {
  test::Screen screen;
  test::TempDir d{"client_ai"};
  test::Env home{"HOME", (d / "home").string()}, config{"XDG_CONFIG_HOME", (d / "config").string()}, data{"XDG_DATA_HOME", (d / "data").string()};
  test::Env path{"PATH", (d / "bin").string() + ":/usr/bin:/bin"}, terminal{"TERMINAL", (d / "bin/term").string()}, shell{"SHELL", "/bin/true"};
  gui::GuiSettings settings;
  gui::Worker worker;
  gui::State s;
  gui::AiLink ai;
  static std::filesystem::path made(const test::TempDir& d, const std::string& toml) {
    gui::set_lang(gui::Lang::En);
    const auto root = d / "p";
    test::write(d / "bin/term", "#!/bin/sh\nshift\nexec \"$@\"\n");
    for (const char* ai : {"claude", "codex"}) test::write(d / "bin" / ai, "#!/bin/sh\nprintf '%s\\n' \"${0##*/}\" \"$@\" > told.tmp\nmv told.tmp told\n");
    for (const char* f : {"term", "claude", "codex"}) std::filesystem::permissions(d / "bin" / f, std::filesystem::perms::owner_all);
    test::write(root / "project.ksl", "@project p\nlang    python\n");
    test::write(root / "blocks/shop/block.ksl", "@block shop\npurpose sells\nkind group\n");
    test::write(root / "blocks/shop/cart/block.ksl", "@block shop.cart\npurpose holds\nkind leaf\nthread any\n");
    test::write(root / ".mcp.json", R"({"mcpServers": {"karkas": {"command": "/bin/sh", "args": ["mcp"]}}})");
    test::write(root / "karkas.toml", toml);
    return root;
  }
  explicit Window(const std::string& toml = "") : worker(made(d, toml), project::Config{}, [] {}), s(worker, settings, false, d / "p", [] {}), ai(s) {
    for (int i = 0; i < 500 && !ai.scanned(); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      ai.poll_scan();
    }
    REQUIRE(ai.scanned());
  }
  std::string told() {
    for (int i = 0; i < 500 && !std::filesystem::exists(d / "p/told"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    return test::read(d / "p/told");
  }
};

}  // namespace

TEST_CASE("client ai: a block can have each AI that is connected, with each of its models") {
  Window w("[models.strong]\nprovider = \"anthropic\"\nmodel = \"claude-opus-5-5\"\n");
  const auto groups = w.ai.choices();
  REQUIRE(groups.size() == 1);  // not Codex, which is not connected, and no model behind a key
  CHECK(groups[0].title == "Claude Code");
  REQUIRE(groups[0].models.size() > 2);
  CHECK(groups[0].models[0].tier == "claude");
  CHECK(groups[0].models[1].tier.starts_with("claude:"));

  w.ai.set_pin("blocks", "shop", groups[0].models[1].tier);
  const auto own = project::block_ai(w.ai.cfg(), "shop.cart");
  REQUIRE(own);
  CHECK(own->client == "claude");
  CHECK(own->block == "shop");
  CHECK(w.ai.tier_label(groups[0].models[1].tier) == "Claude Code, " + groups[0].models[1].name);
  CHECK_FALSE(w.ai.efforts(groups[0].models[1].tier).empty());
  w.ai.set_pin("blocks", "shop", "");
  CHECK_FALSE(project::block_ai(w.ai.cfg(), "shop"));
}

TEST_CASE("client ai: one that was chosen and is gone is still named, and cannot be chosen anew") {
  Window w("[blocks]\nshop = \"codex\"\n");
  const auto groups = w.ai.choices();
  REQUIRE(groups.size() == 2);
  CHECK(groups[1].title == "Codex CLI");
  CHECK_FALSE(groups[1].models[0].usable);
  CHECK(w.ai.tier_label("codex") == "Codex CLI, not connected");
}

TEST_CASE("client ai: a click opens its chat in the project, for a block with its task and its model") {
  Window w("[blocks]\nshop = \"claude:opus\"\n[effort.blocks]\nshop = \"high\"\n");
  w.ai.open_client("claude");
  CHECK(w.told() == "claude\n");
  CHECK(w.ai.said().text == "Opened: Claude Code");
  CHECK_FALSE(w.ai.said().failed);
  std::filesystem::remove(w.d / "p/told");
  w.ai.open_client("claude", "shop.cart");
  const auto told = w.told();
  CHECK(told.starts_with("claude\n--model\nopus\n--effort\nhigh\n"));
  CHECK(base::contains(told, "The block shop.cart of this Karkas project is yours."));
}
#endif
