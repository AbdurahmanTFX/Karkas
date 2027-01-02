// The inspector drawn into memory, without a window (docs/adr/0102).
#include <doctest/doctest.h>
#include <imgui.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

#include "kk/base/text.hpp"
#include "kk/gui/inspector.hpp"
#include "kk/gui/marks.hpp"
#include "kk/gui/note_book.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/tiles.hpp"
#include "kk/gui/worker.hpp"  // brings project::Config, which it is made with
#include "kk/test/code_project.hpp"
#include "kk/test/screen.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;

namespace {

struct Window {
  test::Screen screen{ImVec2(900, 2000)};
  gui::GuiSettings settings;
  gui::Worker worker;
  gui::State s;
  gui::NoteBook book{s};
  gui::Marks marks{s};
  gui::Tiles tiles{s};
  gui::Inspector inspector{s, book, marks, tiles};

  explicit Window(const std::filesystem::path& root) : worker(root, project::Config{}, [] {}), s(worker, settings, false, root, [] {}) {}
  bool until(const std::function<bool(const gui::Model&)>& ready) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (std::chrono::steady_clock::now() < end) {
      worker.set_request(s.req);
      if (const auto m = worker.model(); m != nullptr && ready(*m)) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
  }
  std::string words() {
    const auto m = worker.model();
    const auto page = [&] { inspector.draw(*m); };
    (void)screen.frame(400, page);  // its size comes from the frame before
    return screen.words(400, page);
  }
};

// One part with a promise; the program that uses it has none, so the project says nothing to the outside.
test::CodeProject toy() {
  return test::CodeProject(
      {{"words.ksl", test::words_ksl("type data \"anything\"\ntype table is=data \"what symbols are read with\"\n")},
       {"lib/block.ksl", "@block lib\npurpose reads tables\nkind    leaf\nthread  any\nfn      build_table(n) -> int\npart    table code=0123456789abcdef build_table\n"
                         "give    table.G1 builds(table) ev=build_table at=0123456789abcdef\n"},
       {"lib/api/lib.hpp", "#pragma once\nint build_table(int n);\n"},
       {"lib/impl/lib.cpp", "#include \"lib.hpp\"\nint build_table(int n) { return n; }\n"},
       {"app/block.ksl", "@block app\npurpose starts the program\nkind    entry\nthread  main\ncall    lib:build_table\n"},
       {"app/impl/main.cpp", "#include \"lib.hpp\"\nint main() { return build_table(0); }\n"}});
}

}  // namespace

TEST_CASE("inspector: no model of Karkas is offered to write promises where the user's AI does the work (ADR 0128)") {
  const auto p = toy();
  Window w(p.path());
  w.s.select("lib");
  REQUIRE(w.until([](const gui::Model& m) { return m.formulas && m.formulas->scope == "lib"; }));
  const auto seen = [&](bool tool) {
    w.s.tool = tool;
    (void)w.words();
    for (auto* x : ImGui::GetCurrentContext()->Windows) {  // the tile as large as the screen: all of it is drawn
      if (x->ParentWindow == nullptr && std::string(x->Name) != "panel") ImGui::SetWindowSize(x->Name, ImVec2(600, 1900));
    }
    return w.screen.seen(400, [&] { w.inspector.draw(*w.worker.model()); });
  };
  (void)seen(false);
  w.screen.click(w.screen.place("Formal"), 400, [&] { w.inspector.draw(*w.worker.model()); });
  const auto agents = seen(false);
  CHECK_MESSAGE(base::contains(agents, "Bring up to date"), agents);
  CHECK_FALSE(base::contains(seen(true), "Bring up to date"));
}

TEST_CASE("inspector: the promises of a project where all is in order are no empty section") {
  const auto p = toy();
  Window w(p.path());
  REQUIRE(w.until([](const gui::Model& m) { return m.formulas && m.formulas->scope.empty() && !m.formulas->stale.empty(); }));
  CHECK(base::contains(w.words(), "parts whose code changed since: 1"));

  w.worker.confirm_guarantees("lib:table", {});
  REQUIRE(w.until([](const gui::Model& m) { return m.formulas && m.formulas->scope.empty() && m.formulas->stale.empty(); }));
  REQUIRE(w.worker.model()->formulas->gives.empty());
  REQUIRE(w.worker.model()->formulas->needs.empty());
  const auto words = w.words();
  CAPTURE(words);
  CHECK(base::contains(words, "FORMAL PROMISES (1/2)"));
  CHECK(base::contains(words, "in order: no code changed since"));
}
