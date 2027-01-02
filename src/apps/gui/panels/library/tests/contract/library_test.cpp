// The library drawn into memory, without a window (docs/adr/0103): in every width, in projects of every kind, clicked all over. No AI is
// near: a script stands in for the karkas that would ask it.
#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <sys/stat.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/library_account.hpp"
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
  std::string address;  // of the library in the internet
  gui::LibraryAccount account;
  gui::LibraryPanel panel;

  explicit Window(const std::filesystem::path& root, const std::string& ai_lacks = "AI: not configured", const std::filesystem::path& cli = "no_such_program")
      : worker(root, project::Config{}, [] {}), s(worker, settings, false, root, [] {}), account(s, [this] { return address; }, cli, root / "account.json"), panel(s, account, [ai_lacks] { return ai_lacks; }, cli) {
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
  // As in the program: the list in the side bar, the page in the middle. `part`: only one of them.
  enum Part { Both, List, Page } part = Both;
  void page() {
    const auto held = worker.model();
    const auto& m = *held;
    panel.take_dropped(m);
    if (part == List) return panel.draw_list(m, true);
    if (part == Page) return panel.draw_page(m);
    const float side = ImGui::GetContentRegionAvail().x * 0.3f;
    ImGui::BeginChild("library_left", ImVec2(side, 0));
    panel.draw_list(m, true);
    ImGui::EndChild();
    ImGui::SameLine(0, 0);
    ImGui::BeginChild("library_right");
    panel.draw_page(m);
    ImGui::EndChild();
  }
  test::Drawn draw(float width) {
    return screen.frame(width, [this] { page(); });
  }
  void click(float x, float y, float width) {
    screen.click(ImVec2(x, y), width, [this] { page(); });
  }
  // Presses what has these ids, wherever it stands in the part of the tab with this name.
  void press(const char* part, std::initializer_list<Id> ids, float width) {
    for (const auto* x : ImGui::GetCurrentContext()->Windows) {
      const std::string_view name = x->Name;
      if (!x->Active || !base::contains(name.substr(name.rfind('/') + 1), part)) continue;  // not what stands inside it
      auto id = x->ID;
      for (const auto& step : ids) id = step.below(id);
      ImGui::ActivateItemByID(id);
    }
    for (int i = 0; i < 2; ++i) (void)draw(width);
  }
  std::string words(float width) {
    return screen.words(width, [this] { page(); });
  }
  // The small arrows in the upper right corner of the list.
  void click_update(float width) {
    (void)draw(width);
    const auto& all = ImGui::GetCurrentContext()->Windows;
    const auto found = std::ranges::find_if(all, [](const auto* x) { return x->Active && base::contains(x->Name, "library_left") && !base::contains(x->Name, "library_list"); });
    REQUIRE(found != all.end());
    const auto* list = *found;
    float em = 0;
    (void)screen.frame(width, [&] { em = ImGui::GetFontSize(), page(); });
    CAPTURE(em);
    click(list->Pos.x + list->Size.x - em * 0.8f, list->Pos.y + em * 1.2f, width);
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

namespace {

void click_everywhere(Window::Part part, std::initializer_list<float> widths) {
  for (const float width : widths) {
    CAPTURE(width);
    const test::TempDir p;
    python_project(p);
    Window w(p.path());
    if (part == Window::Page) {
      w.type("cache", 1300);
      w.press("library_list", {"cache", "node"}, 1300);
    }
    w.part = part;
    if (part == Window::List) ImGui::GetStyle().WindowPadding = ImVec2(10, 8);  // that of the side bar
    (void)w.draw(width);
    const auto drawn = w.draw(width);
    REQUIRE_FALSE(drawn.empty());
    CHECK(drawn.max.x <= width);
    if (part == Window::List) w.type("keeps values for a minute", width);
    CHECK(w.draw(width).max.x <= width);
    for (float y = 6; y < 700; y += 38) {
      for (float x = 12; x < width; x += 61) w.click(x, y, width);
    }
  }
}

}  // namespace

TEST_CASE("library: the list stays inside a side bar of any width, whatever is clicked in it") { click_everywhere(Window::List, {700.0f, 420.0f, 260.0f, 120.0f}); }

TEST_CASE("library: the page of a block stays inside a window of any width, whatever is clicked in it") { click_everywhere(Window::Page, {1300.0f, 700.0f, 420.0f, 260.0f}); }

TEST_CASE("library: a block chosen in the list has the middle of the window, looking for one leaves the schema there") {
  const test::TempDir p;
  python_project(p);
  Window w(p.path());
  w.type("cache", 1300);
  CHECK_FALSE(w.s.shown.library);
  w.press("library_list", {"cache", "node"}, 1300);
  CHECK(w.s.shown.library);
  CHECK(w.s.ask.editor_tab == gui::kLibraryTab);
  w.part = Window::Page;
  CHECK(base::contains(w.words(900), "Take into the project"));
  w.part = Window::List;
  const auto list = w.words(300);
  CHECK_FALSE(base::contains(list, "Take into the project"));
  CHECK(base::contains(list, "{ cache }"));  // its search
}

TEST_CASE("library: a block is drawn as a block, a click on a guarantee makes it a line of the block somebody needs") {
  const test::TempDir p;
  python_project(p);
  Window w(p.path());
  for (int i = 0; i < 2; ++i) (void)w.draw(1300);
  w.press("library_list", {"save_file", "node"}, 1300);
  const auto words = [&] {  // however its lines are broken
    auto all = base::replace_all(w.words(1300), "\n", " ");
    while (base::contains(all, "  ")) all = base::replace_all(std::move(all), "  ", " ");
    return all;
  };
  const auto page = words();
  CHECK(base::contains(page, "save(path, text"));
  CHECK_FALSE(base::contains(page, "Tick what you need"));  // it is said when the mouse is there
  CHECK_FALSE(base::contains(page, "cases:"));
  CHECK_FALSE(base::contains(page, "[x]"));

  const auto needed = [&] {
    w.press("library_list", {"needed"}, 1300);
    auto all = words();
    w.press("library_list", {"save_file", "node"}, 1300);
    return all;
  };
  CHECK(base::contains(needed(), "For example"));  // nothing is described yet
  w.press("page_save_file", {"gives", 0, "need"}, 1300);
  CHECK_FALSE(base::contains(needed(), "For example"));
  w.press("page_save_file", {"gives", 0, "need"}, 1300);
  CHECK(base::contains(needed(), "For example"));
}

TEST_CASE("library: a row of the list dragged goes to the schema, a block that is there already is not let go") {
  const test::TempDir p;
  python_project(p);
  test::write(p / "blocks/undo/block.ksl", "@block undo\npurpose keeps the way back\nkind    leaf\nthread  main\norigin  shop:undo@1\n");
  Window w(p.path());
  w.s.open_library();
  w.s.shown.tab = gui::kLibraryTab;  // the page of a block is in front
  w.s.ask.editor_tab.clear();
  w.part = Window::List;
  auto& io = ImGui::GetIO();
  // The kind of what is dragged when this row is, once the mouse has found it.
  const auto drag = [&](const char* node) -> std::string {
    for (float y = 4; y < 690; y += 12) {
      io.AddMousePosEvent(60, y);
      for (int i = 0; i < 2; ++i) (void)w.draw(300);
      const auto& all = ImGui::GetCurrentContext()->Windows;
      if (std::ranges::none_of(all, [&](const auto* x) { return base::contains(x->Name, "library_list") && Id("node").below(Id(node).below(x->ID)) == ImGui::GetHoveredID(); })) continue;
      io.AddMouseButtonEvent(0, true);
      io.AddMousePosEvent(200, y + 2);
      for (int i = 0; i < 4; ++i) (void)w.draw(300);
      const auto* d = ImGui::GetDragDropPayload();
      const std::string kind = d == nullptr || d->Data == nullptr ? "" : d->DataType;
      if (d != nullptr && d->Data != nullptr) CHECK(std::string(static_cast<const char*>(d->Data)) == node);
      io.AddMouseButtonEvent(0, false);
      for (int i = 0; i < 2; ++i) (void)w.draw(300);
      return kind;
    }
    return "no such row";
  };
  CHECK(drag("save_file") == gui::kLibraryDrag);
  CHECK(w.s.ask.editor_tab == gui::kSchemaTab);  // the schema comes to the front, the page is not opened
  w.s.ask.editor_tab.clear();
  CHECK(drag("undo") == "nothing to drop");
  CHECK(w.s.ask.editor_tab.empty());
}

TEST_CASE("library: a block let go over the schema becomes a change that is shown there, called by the block it was let go on") {
  const test::TempDir p;
  python_project(p);
  test::write(p / "blocks/cache/block.ksl", "@block cache\npurpose keeps things of its own\nkind    leaf\nthread  main\n");
  Window w(p.path());
  (void)w.draw(1300);
  w.s.ask.library_drop = {.node = "undo", .into = "", .user = "app", .here = true, .x = 40, .y = 70};
  (void)w.draw(1300);
  CHECK_FALSE(w.s.ask.library_drop);
  REQUIRE(w.until([&] { return w.worker.model()->took.count == 1; }));
  (void)w.draw(1300);
  const auto id = w.worker.model()->took.change;
  REQUIRE_FALSE(id.empty());
  CHECK(w.s.req.change == id);
  CHECK(w.s.lit.dropped.change == id);
  CHECK(w.s.lit.dropped.here);
  CHECK(w.s.lit.dropped.x == 40);
  CHECK(w.s.lit.ghost_shown == id);  // the schema stays as it is
  CHECK_FALSE(w.s.shown.library);
  const auto change = test::read(p / ".karkas/changes" / (id + ".ksl"));
  CHECK(base::contains(change, "@block undo"));
  CHECK(base::contains(change, "undo:"));  // app calls it

  // What cannot be taken says why, on the page of the block.
  w.s.ask.library_drop = {.node = "cache", .into = "", .user = "", .here = true, .x = 0, .y = 0};
  (void)w.draw(1300);
  REQUIRE(w.until([&] { return w.worker.model()->took.count == 2; }));
  (void)w.draw(1300);
  CHECK(w.s.shown.library);
  CHECK(base::contains(w.words(1300), "is a block of the project already"));
  CHECK(w.s.lit.dropped.change == id);
}

TEST_CASE("library: a block somebody saved stands on a shelf of its own, in every project, until it is removed there") {
  test::TempDir p;
  python_project(p);
  Window w(p.path());
  for (int i = 0; i < 2; ++i) (void)w.draw(1300);
  const auto shelf = [&](int n) { w.press("library_left", {"shelves", n, "tab"}, 1300); };
  shelf(1);
  CHECK(base::contains(w.words(1300), "Nothing is saved yet"));
  shelf(0);
  // On the page of a block, or on its row under the mouse.
  w.press("library_list", {"cache", "node"}, 1300);
  w.press("page_cache", {std::string(gui::icon(gui::Icon::Bookmark)) + "  Save##save"}, 1300);
  CHECK(w.settings.library_saved == std::vector<std::string>{"cache"});
  w.press("library_list", {"router", "node"}, 1300);
  w.press("page_router", {std::string(gui::icon(gui::Icon::Bookmark)) + "  Save##save"}, 1300);
  CHECK(w.settings.library_saved == std::vector<std::string>{"router", "cache"});  // the last one first
  w.settings.library_saved.emplace_back("was_there_once");
  shelf(1);
  w.press("library_list", {"pager", "node"}, 1300);  // it is not on this shelf
  CHECK(base::contains(w.words(1300), "router"));    // the page that was open
  w.press("library_list", {"cache", std::string(gui::icon(gui::Icon::Trash)) + "##mark"}, 1300);
  CHECK(w.settings.library_saved == std::vector<std::string>{"router", "was_there_once"});
  w.press("library_list", {"was_there_once", std::string(gui::icon(gui::Icon::Trash)) + "##mark"}, 1300);  // the library has it no more, it can still be removed
  CHECK(w.settings.library_saved == std::vector<std::string>{"router"});
}

TEST_CASE("library: a topic is found by typing in its list, Enter takes it") {
  const test::TempDir p;
  python_project(p);
  Window w(p.path());
  for (int i = 0; i < 2; ++i) (void)w.draw(1300);
  REQUIRE(base::contains(w.words(1300), "Data ("));
  const auto choose = [&](const char* typed) {
    w.press("library_left", {"topic"}, 1300);
    for (int i = 0; i < 2; ++i) (void)w.draw(1300);
    ImGui::GetIO().AddInputCharactersUTF8(typed);
    for (int i = 0; i < 2; ++i) (void)w.draw(1300);
    const auto words = w.words(1300);
    w.enter(1300);
    for (int i = 0; i < 2; ++i) (void)w.draw(1300);
    return words;
  };
  CHECK(base::contains(choose("no such topic"), "Nothing found"));
  CHECK(base::contains(w.words(1300), "Data ("));  // nothing is chosen by that
  ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
  (void)w.draw(1300);
  ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
  for (int i = 0; i < 2; ++i) (void)w.draw(1300);
  (void)choose("gam");
  const auto words = w.words(1300);
  CHECK(base::contains(words, "Games ("));
  CHECK_FALSE(base::contains(words, "Data ("));
  CHECK_FALSE(base::contains(words, "Nothing found"));  // the list is closed
}

TEST_CASE("library: the language of a block is chosen from a list that opens, with those of the project alone") {
  const test::TempDir p;
  python_project(p);
  test::write(p / "project.ksl", "@project post\nlang    python javascript\n");
  Window w(p.path());
  w.type("cache", 1300);
  w.press("library_list", {"cache", "node"}, 1300);
  w.part = Window::Page;
  for (const char* l : {"C/C++", "JavaScript", "Python"}) CHECK_MESSAGE(!base::contains(w.words(900), l), l);  // no row of buttons
  w.press("page_cache", {"language"}, 900);
  const auto open = w.words(900);
  CHECK(base::contains(open, "JavaScript"));
  CHECK(base::contains(open, "Python"));
  CHECK_FALSE(base::contains(open, "C/C++"));
  w.press("##Popup", {"Python###python"}, 900);
  CHECK_FALSE(base::contains(w.words(900), "JavaScript"));  // chosen, the list is closed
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
    const auto d = w.draw(900);
    CHECK(d.max.x <= 900.0F);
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
  for (int i = 0; i < 3; ++i) (void)w.screen.frame(900, [&] { w.panel.draw_list(other, true), w.panel.draw_page(other); });
}

TEST_CASE("library: where the user's AI does the work the description goes to its chat, no model is asked (ADR 0128)") {
  const test::TempDir p;
  python_project(p);
  Window w(p.path(), "", fake_cli(p));
  w.s.tool = true;
  ImGui::SetClipboardText("");
  w.type("keeps pages", 900);
  w.enter(900);
  for (int i = 0; i < 20; ++i) (void)w.draw(900);
  CHECK_FALSE(std::filesystem::exists(p / "asked"));
  const std::string handed = ImGui::GetClipboardText();
  CHECK_MESSAGE(base::contains(handed, "kk_shop"), handed);
  CHECK_MESSAGE(base::contains(handed, "\nkeeps pages"), handed);
}

TEST_CASE("library: a small button in the upper right corner brings the library up to date, and one word says that it did") {
  const test::TempDir p;
  python_project(p);
  const auto cli = p / "karkas";
  const auto answers = [&](const std::string& json) {
    test::write(cli, "#!/bin/sh\nprintf '%s|' \"$@\" >> \"$(dirname \"$0\")/asked\"\necho '" + json + "'\n");
    ::chmod(cli.c_str(), 0755);
  };
  answers(R"({"serial": 2, "date": "2026-12-25", "added": ["camera_9d 2", "cache 2"], "renewed": ["pager 3"], "removed": ["undo 1"], "problems": []})");
  Window w(p.path(), "", cli);
  const auto update = [&](float width) {
    std::filesystem::remove(p / "asked");
    w.click_update(width);
    REQUIRE(w.until([&] { return std::filesystem::exists(p / "asked"); }));
  };
  for (const float width : {420.0f, 1300.0f}) {
    CAPTURE(width);
    update(width);
    CHECK(base::contains(test::read(p / "asked"), "shop|update|--json|"));
    REQUIRE(w.until([&] { return base::contains(w.words(width), "Updated"); }));
    const auto words = w.words(width);
    for (const char* no : {"camera_9d", "New blocks", "Newer versions", "undo 1"}) CHECK_MESSAGE(!base::contains(words, no), no);
  }

  // What needs a person is still said.
  answers(R"({"serial": 2, "date": "2026-12-25", "added": ["camera_9d 2"], "renewed": [], "removed": [], "problems": ["pager 3: its text is not the signed one"]})");
  update(1300);
  REQUIRE(w.until([&] { return base::contains(w.words(1300), "Not brought"); }));
  CHECK_FALSE(base::contains(w.words(1300), "Updated"));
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

TEST_CASE("library: it opens to whoever is signed in there, the others see the way in and no block") {
  const test::TempDir p;
  python_project(p);
  Window w(p.path());
  const auto shows = [&](const std::string& text) {
    return w.until([&] { return base::contains(w.words(1300), text); });
  };
  CHECK(shows("Data ("));  // no library in the internet: nobody to sign in to
  w.press("library_list", {"cache", "node"}, 1300);
  REQUIRE(base::contains(w.words(1300), "Take into the project"));
  w.address = "https://library.example";
  REQUIRE(shows("Sign in to open the library"));
  for (const auto part : {Window::Both, Window::List, Window::Page}) {
    w.part = part;
    const auto words = w.words(1300);
    CAPTURE(words);
    CHECK_FALSE(base::contains(words, "Data ("));
    CHECK_FALSE(base::contains(words, "Take into the project"));
    CHECK(base::contains(words, "Sign in"));
  }
  w.part = Window::Both;
  test::write(p / "account.json", R"({"address": "https://library.example", "key": "the-key", "account": "github:7", "login": "ann7", "author": "ann"})");
  CHECK(shows("Take into the project"));  // the page that was open, nothing was asked over the internet
  CHECK_FALSE(base::contains(w.words(1300), "Sign in"));
  std::filesystem::remove(p / "account.json");  // signed out
  CHECK(shows("Sign in to open the library"));
  CHECK_FALSE(base::contains(w.words(1300), "Take into the project"));
}

#ifndef _WIN32  // the fake karkas is a shell script (docs/adr/0046)
TEST_CASE("library: the first look after the sign-in brings the blocks, by itself and once (ADR 0116)") {
  const test::TempDir p, home;
  python_project(p);
  const auto store = home / "library";
  const test::Env there("KARKAS_LIBRARY", store.string());
  const auto cli = p / "karkas";
  // Fails as long as there is no file "net".
  test::write(cli, "#!/bin/sh\ncd \"$(dirname \"$0\")\"\necho \"$@\" >> asked\nif [ ! -f net ]; then echo 'karkas: no internet' >&2; exit 1; fi\n"
                   "mkdir -p '" + store.string() + "'\nln -s '" KK_SOURCE_DIR "/templates/shop' '" + store.string() + "/blocks'\necho '{\"serial\": 1, \"added\": [\"cache 1\"]}'\n");
  ::chmod(cli.c_str(), 0755);
  Window w(p.path(), "", cli);
  const auto shows = [&](const std::string& text) {
    return w.until([&] { return base::contains(w.words(1300), text); });
  };
  CHECK(shows("there are no blocks of your own yet"));  // switched off: nobody is asked
  w.address = "https://library.example";
  REQUIRE(shows("Sign in to open the library"));
  CHECK_FALSE(std::filesystem::exists(p / "asked"));  // nor before the sign-in
  test::write(p / "account.json", R"({"address": "https://library.example", "key": "the-key", "account": "github:7", "login": "ann7", "author": "ann"})");
  CHECK(shows("no internet"));
  CHECK(shows("No blocks lie on this computer yet"));
  for (int i = 0; i < 20; ++i) (void)w.draw(1300);
  const auto asked = test::read(p / "asked");
  CHECK(base::contains(asked, "shop update --json"));
  CHECK(std::ranges::count(asked, '\n') == 1);
  test::write(p / "net", "");
  w.click_update(1300);
  CHECK(shows("Data ("));
  CHECK_FALSE(base::contains(w.words(1300), "No blocks lie on this computer yet"));
}

TEST_CASE("library: a block that came from the internet while the AI looked stands in its answer (ADR 0118)") {
  const test::TempDir p, home;
  python_project(p);
  const auto store = home / "library";
  std::filesystem::create_directories(store / "blocks");
  std::filesystem::copy(KK_SOURCE_DIR "/templates/shop/cache", store / "blocks/cache", std::filesystem::copy_options::recursive);
  const test::Env there("KARKAS_LIBRARY", store.string());
  const auto cli = p / "karkas";
  test::write(cli, "#!/bin/sh\ncp -r '" KK_SOURCE_DIR "/templates/shop/login' '" + store.string() + "/blocks/'\n"
                   "echo '· library: as it is in the internet, catalogue 7 of 2026-12-26, came just now: login 1'\n"
                   "echo '{\"blocks\": [{\"block\": \"login\", \"why\": \"people sign in with it\"}, {\"block\": \"nobody_has_it\", \"why\": \"a slip\"}]}'\n");
  ::chmod(cli.c_str(), 0755);
  Window w(p.path(), "", cli);
  const auto shows = [&](const std::string& text) {
    return w.until([&] { return base::contains(w.words(1300), text); });
  };
  REQUIRE(shows("Data (1)"));
  w.type("people sign in", 1300);
  w.enter(1300);
  CHECK(shows("AI suggests"));  // not that the library has no such block
}

TEST_CASE("library: while nobody is signed in there is a button for it, the code is shown to be compared, then the button is gone") {
  const test::TempDir p;
  python_project(p);
  const auto cli = p / "karkas";
  // Waits for the yes as long as there is no file "yes".
  test::write(cli, "#!/bin/sh\ncd \"$(dirname \"$0\")\"\necho \"$@\" >> asked\necho '· BCDF-GHJK https://library.example/device?code=BCDF-GHJK'\n"
                   "while [ ! -f yes ]; do sleep 0.05; done\ncp yes account.json\necho '{\"sent\": [{\"id\": 4, \"name\": \"ann/steps\", \"version\": 2, \"status\": \"waiting\"}]}'\n");
  ::chmod(cli.c_str(), 0755);
  Window w(p.path(), "", cli);
  const auto in = gui::with_icon(gui::Icon::User, "Sign in");
  const auto shows = [&](const std::string& text) {
    return w.until([&] { return base::contains(w.words(1300), text); });
  };
  CHECK_FALSE(base::contains(w.words(1300), in));  // no library, nobody to sign in to
  w.address = "https://library.example";
  CHECK(shows(in));
  w.press("library_left", {"account", in}, 1300);
  CHECK(shows("BCDF-GHJK"));
  CHECK(base::contains(test::read(p / "asked"), "shop login --json"));
  CHECK_FALSE(w.account.who());
  test::write(p / "yes", R"({"address": "https://library.example", "key": "the-key", "account": "github:7", "login": "ann7", "author": "ann"})");
  REQUIRE(w.until([&] { return w.account.who().has_value(); }));
  const auto words = w.words(1300);
  CHECK_FALSE(base::contains(words, in));
  CHECK_FALSE(base::contains(words, "BCDF-GHJK"));
  CHECK_FALSE(base::contains(words, "the-key"));
  CHECK(w.account.sent() == std::vector<shop::Sent>{{.id = 4, .name = "ann/steps", .version = 2, .status = "waiting", .remark = ""}});
  // The key of another library is none here.
  w.address = "https://other.example";
  CHECK(w.until([&] { return (void)w.draw(1300), !w.account.who(); }));
}

TEST_CASE("library: a sign-in that is given up or goes wrong leaves the button there, and says why") {
  const test::TempDir p;
  python_project(p);
  const auto cli = p / "karkas";
  test::write(cli, "#!/bin/sh\ncd \"$(dirname \"$0\")\"\nif [ -f wrong ]; then echo 'karkas: the page said no' >&2; exit 1; fi\necho '· BCDF-GHJK https://library.example/device'\nexec sleep 30\n");
  ::chmod(cli.c_str(), 0755);
  Window w(p.path(), "", cli);
  w.address = "https://library.example";
  const auto in = gui::with_icon(gui::Icon::User, "Sign in");
  const auto shows = [&](const std::string& text) {
    return w.until([&] { return base::contains(w.words(1300), text); });
  };
  REQUIRE(shows(in));
  w.press("library_left", {"account", in}, 1300);
  REQUIRE(shows("BCDF-GHJK"));
  w.press("library_left", {"account", "Cancel"}, 1300);
  CHECK(shows(in));
  test::write(p / "wrong", "");
  w.press("library_left", {"account", in}, 1300);
  CHECK(shows("the page said no"));
  CHECK(base::contains(w.words(1300), in));
}

TEST_CASE("library: a block of the project becomes one of one's own, its page says what it lacks before a moderator gets it (ADR 0113)") {
  const test::TempDir p, home;
  const test::Env there("KARKAS_LIBRARY", (home / "library").string());
  python_project(p);
  test::write(p / "blocks/steps/block.ksl", "@block steps\npurpose counts\nkind    leaf\nthread  main\nfn      next() -> int\ninv     every number is one more than the last\n");
  test::write(p / "blocks/steps/steps.py", "n = 0\n\n\ndef next():\n    global n\n    n += 1\n    return n\n");
  const auto account = [&](const std::string& author) {
    test::write(p / "account.json", R"({"address": "https://library.example", "key": "the-key", "account": "github:7", "login": "ann7", "author": ")" + author + "\"}");
  };
  account("");
  const auto cli = p / "karkas";
  test::write(cli, "#!/bin/sh\necho '{\"sent\": []}'\n");
  ::chmod(cli.c_str(), 0755);
  Window w(p.path(), "", cli);
  const auto shows = [&](const std::string& text) {
    return w.until([&] { return base::contains(w.words(1300), text); });
  };
  w.worker.pack_block("steps");
  REQUIRE(w.until([&] { return w.worker.model()->packed.count == 1; }));
  CHECK_MESSAGE(w.worker.model()->packed.error.empty(), w.worker.model()->packed.error);
  CHECK(std::filesystem::exists(home / "my_blocks/steps/node.ksl"));
  REQUIRE(w.until([&] { return w.worker.model()->shop.nodes->find("steps") != nullptr; }));
  CHECK(shows("next() -> int"));  // its page is open
  CHECK(shows("my_blocks"));
  CHECK_FALSE(base::contains(w.words(1300), "For everybody"));  // there is no library of all here
  w.address = "https://library.example";
  CHECK(shows("Choose your name as an author first"));
  account("ann");
  CHECK(shows("has to say: by ann"));
  const auto words = w.words(1300);
  CHECK(base::contains(words, "It still lacks:"));
  CHECK_FALSE(base::contains(words, "Hand it in to the moderator"));
}
#endif
