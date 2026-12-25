// The library drawn into memory, without a window (docs/adr/0103): in every width, in projects of every kind, clicked all over. No AI is
// near: a script stands in for the karkas that would ask it.
#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <sys/stat.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <thread>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/icons.hpp"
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

// A step on the way to something on a page: ImGui::PushID and labels, words or numbers.
struct Id {
  std::string text;
  int number = 0;
  Id(const char* t) : text(t) {}
  Id(std::string t) : text(std::move(t)) {}
  Id(int n) : number(n) {}
  [[nodiscard]] ImGuiID below(ImGuiID from) const { return text.empty() ? ImHashData(&number, sizeof number, from) : ImHashStr(text.c_str(), 0, from); }
};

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
  // Presses what has these ids, wherever it stands in the part of the tab with this name.
  void press(const char* part, std::initializer_list<Id> ids, float width) {
    for (const auto* x : ImGui::GetCurrentContext()->Windows) {
      if (!x->Active || !base::contains(x->Name, part)) continue;
      auto id = x->ID;
      for (const auto& step : ids) id = step.below(id);
      ImGui::ActivateItemByID(id);
    }
    for (int i = 0; i < 2; ++i) (void)draw(width);
  }
  std::string words(float width) {
    return screen.words(width, [this] { page(); });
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

TEST_CASE("library: what a take came to stands on the page it was asked for on, until another variant is chosen") {
  const test::TempDir p;
  python_project(p);
  test::write(p / "blocks/cache/block.ksl", "@block cache\npurpose keeps things of its own\nkind    leaf\nthread  main\n");
  Window w(p.path());
  for (const auto& [i, guarantee] : {std::pair(0, "undo.G1"), std::pair(1, "cache.G1")}) {
    for (int k = 0; k < 2; ++k) (void)w.draw(1300);
    w.press("page_", {"gives", i, "##line"}, 1300);
    ImGui::GetIO().AddInputCharactersUTF8(guarantee);
  }
  for (int k = 0; k < 2; ++k) (void)w.draw(1300);
  w.press("library_list", {"cache", "node"}, 1300);
  w.press("page_", {gui::with_icon(gui::Icon::Plus, "Take into the project")}, 1300);
  REQUIRE(w.until([&] { return w.worker.model()->took.count == 1; }));
  const std::string refused = "is a block of the project already";
  CHECK(base::contains(w.words(1300), refused));

  w.press("page_", {"SQLite###sqlite"}, 1300);
  CHECK_FALSE(base::contains(w.words(1300), refused));
  w.press("library_list", {"needed"}, 1300);  // there several blocks can be taken at once, and it is said what that came to
  CHECK(base::contains(w.words(1300), "Together they give more"));
  CHECK_FALSE(base::contains(w.words(1300), refused));
}

#ifndef _WIN32  // the fake karkas is a shell script (docs/adr/0046)

// It writes down what it was asked, and names the cache.
std::filesystem::path fake_cli(const test::TempDir& p) {
  const auto cli = p / "karkas";
  test::write(cli, "#!/bin/sh\nprintf '%s|' \"$@\" >> \"$(dirname \"$0\")/asked\"\necho '{\"blocks\": [{\"block\": \"cache\", \"why\": \"keeps pages\"}]}'\n");
  ::chmod(cli.c_str(), 0755);
  return cli;
}

TEST_CASE("library: a block found by what only its code on a base does is opened on that base") {
  const test::TempDir p;
  python_project(p);
  Window w(p.path());
  const auto opened = [&](const char* words) {
    w.type(words, 1300);
    w.press("library_list", {"cache", "node"}, 1300);
    return w.words(1300);
  };
  const auto plain = opened("cache");
  CAPTURE(plain);
  REQUIRE(base::contains(plain, "SQLite"));  // it may be chosen
  CHECK_FALSE(base::contains(plain, "survives a restart"));
  const auto kept = opened(" that is kept on the disk");  // the words go on
  CAPTURE(kept);
  CHECK(base::contains(kept, "survives a restart"));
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

TEST_CASE("library: a question that runs is not asked twice, and it ends with the description it is about") {
  const test::TempDir p;
  python_project(p);
  const auto cli = p / "karkas";
  test::write(cli, "#!/bin/sh\ncd \"$(dirname \"$0\")\"\ntrap 'kill $!; echo >> ended; exit 0' TERM\necho >> asked\nsleep 30 &\nwait $!\n");
  ::chmod(cli.c_str(), 0755);
  Window w(p.path(), "", cli);
  const auto times = [&](const char* what) { return std::filesystem::exists(p / what) ? test::read(p / what).size() : 0; };
  const auto becomes = [&](const char* what, std::size_t n) { return w.until([&] { return times(what) == n; }); };
  w.type("keeps pages", 900);
  w.enter(900);
  REQUIRE(becomes("asked", 1));
  w.type("", 900);
  w.enter(900);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  CHECK(times("asked") == 1);
  CHECK(times("ended") == 0);

  w.type(" for a minute", 900);
  w.enter(900);  // another question takes its place
  CHECK(becomes("asked", 2));
  CHECK(becomes("ended", 1));
  w.press("page_", {std::string(gui::icon(gui::Icon::Trash)) + "##clear"}, 900);
  CHECK(becomes("ended", 2));
  CHECK(times("asked") == 2);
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
