// The library drawn into memory, without a window (docs/adr/0103): in every width, in projects of every kind, clicked all over. No AI is
// near: a script stands in for the karkas that would ask it.
#include <doctest/doctest.h>
#include <imgui.h>
#include <sys/stat.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/library_panel.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/test/screen.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

struct Window {
  test::Screen screen{ImVec2(1300, 700)};
  gui::GuiSettings settings;
  gui::Worker worker;
  gui::State s;
  gui::LibraryPanel panel;

  explicit Window(const std::filesystem::path& root, const std::string& ai_lacks = "AI: not configured", const std::filesystem::path& cli = "no_such_program")
      : worker(root, project::Config{}, [] {}), s(worker, settings, false, root, [] {}), panel(s, [ai_lacks] { return ai_lacks; }, cli) {
    s.req.shop = true;
    REQUIRE(until([&] { return worker.model() != nullptr && worker.model()->shop.nodes != nullptr; }));
  }
  bool until(const std::function<bool()>& ready) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (std::chrono::steady_clock::now() < end) {
      worker.set_request(s.req);
      if (ready()) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
  }
  void page() { panel.draw(*worker.model()); }
  test::Drawn draw(float width) {
    return screen.frame(width, [this] { page(); });
  }
  void click(float x, float y, float width) {
    screen.click(ImVec2(x, y), width, [this] { page(); });
  }
  void type(const char* text, float width) {
    s.ask.library_box = true;
    for (int i = 0; i < 3; ++i) (void)draw(width);  // the field has the keyboard a frame later
    ImGui::GetIO().AddInputCharactersUTF8(text);
    for (int i = 0; i < 3; ++i) (void)draw(width);
  }
  void enter(float width) {
    for (const bool down : {true, false}) {
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, down);
      (void)draw(width);
    }
  }
};

void python_project(const test::TempDir& p) {
  test::write(p / "project.ksl", "@project post\nlang    python\n");
  test::write(p / "blocks/app/block.ksl", "@block app\npurpose starts the program\nkind    entry\nthread  main\n");
  test::write(p / "blocks/app/main.py", "print('ready')\n");
}

}  // namespace

TEST_CASE("library: it stays inside a window of any width, whatever is clicked in it") {
  for (const float width : {1300.0f, 700.0f, 420.0f, 260.0f, 120.0f}) {
    CAPTURE(width);
    const test::TempDir p;
    python_project(p);
    Window w(p.path());
    (void)w.draw(width);
    const auto drawn = w.draw(width);
    REQUIRE_FALSE(drawn.empty());
    CHECK(drawn.max.x <= width);
    w.type("keeps values for a minute", width);
    CHECK(w.draw(width).max.x <= width);
    for (float y = 6; y < 700; y += 38) {
      for (float x = 12; x < width; x += 61) w.click(x, y, width);
    }
  }
}

TEST_CASE("library: a project without blocks, and one with code of its own") {
  const test::TempDir fresh;
  test::write(fresh / "project.ksl", "@project post\nlang    auto\n");
  const test::TempDir old;
  test::write(old / "project.ksl", "@project post\nlang    rust\n");
  test::write(old / "blocks/old/block.ksl", "@block old\npurpose sorts the letters\nkind    leaf\nthread  main\nfiles   old.rs\ninv     nothing is lost\n");
  test::write(old / "old.rs", "fn main() {}\n");
  for (const auto* p : {&fresh, &old}) {
    Window w(p->path());
    for (float y = 6; y < 700; y += 46) {
      for (float x = 40; x < 900; x += 123) w.click(x, y, 900);
    }
    CHECK(w.draw(900).max.x <= 900.0F);
  }
}

#ifndef _WIN32  // the fake karkas is a shell script (docs/adr/0046)

// It writes down what it was asked, and names the cache.
std::filesystem::path fake_cli(const test::TempDir& p) {
  const auto cli = p / "karkas";
  test::write(cli, "#!/bin/sh\nprintf '%s|' \"$@\" >> \"$(dirname \"$0\")/asked\"\necho '{\"blocks\": [{\"block\": \"cache\", \"why\": \"keeps pages\"}]}'\n");
  ::chmod(cli.c_str(), 0755);
  return cli;
}

TEST_CASE("library: a model is asked by Enter, about what is described, and by nothing else") {
  const test::TempDir p;
  python_project(p);
  Window w(p.path(), "", fake_cli(p));
  w.type("", 900);
  w.enter(900);  // nothing is described yet
  w.type("keeps pages", 900);
  for (int i = 0; i < 20; ++i) (void)w.draw(900);
  CHECK_FALSE(std::filesystem::exists(p / "asked"));
  w.enter(900);
  REQUIRE(w.until([&] { return std::filesystem::exists(p / "asked") && !test::read(p / "asked").empty(); }));
  CHECK(test::read(p / "asked") == "--project|" + p.path().string() + "|shop|ask|--json|--|keeps pages|");
  for (int i = 0; i < 20; ++i) (void)w.draw(900);  // with its answer

  // A library that has not got the block any more: what was named is forgotten.
  auto other = *w.worker.model();
  other.shop.nodes = std::make_shared<const shop::Catalogue>();
  for (int i = 0; i < 3; ++i) (void)w.screen.frame(900, [&] { w.panel.draw(other); });
}

TEST_CASE("library: nobody is asked while something keeps the AI from answering") {
  const test::TempDir p;
  python_project(p);
  Window w(p.path(), "AI: not configured", fake_cli(p));
  w.type("keeps pages", 900);
  w.enter(900);
  for (int i = 0; i < 20; ++i) (void)w.draw(900);
  CHECK_FALSE(std::filesystem::exists(p / "asked"));
}

#endif
