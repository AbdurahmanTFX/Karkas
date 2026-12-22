// The formulas of the selected block in the window, and a human confirming one there (docs/adr/0095).
#include <doctest/doctest.h>

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "kk/base/text.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;

namespace {

test::CodeProject toy(const std::string& words) {
  return test::CodeProject(
      {{"words.ksl", words},
       {"lib/block.ksl", "@block lib\npurpose reads tables\nkind    leaf\nthread  any\nfn      build_table(n) -> int\npart    table code=0123456789abcdef build_table\n"
                         "give    table.G1 builds(table) ev=build_table at=0123456789abcdef\n"},
       {"lib/api/lib.hpp", "#pragma once\nint build_table(int n);\n"},
       {"lib/impl/lib.cpp", "#include \"lib.hpp\"\nint build_table(int n) { return n; }\n"}});
}

// The model that says what is waited for; the worker thread makes them.
std::shared_ptr<const gui::Model> wait_for(const gui::Worker& w, const std::function<bool(const gui::Model&)>& ready) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (std::chrono::steady_clock::now() < end) {
    if (auto m = w.model(); m && ready(*m)) return m;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return nullptr;
}

}  // namespace

TEST_CASE("window: the formulas of the selected block, and a guarantee a human confirms") {
  auto p = toy(test::words_ksl("type data \"anything\"\ntype table is=data \"what symbols are read with\"\n"));
  gui::Worker w(p.path(), project::Config{}, [] {});
  gui::Request r;
  r.selected = "lib";
  w.set_request(r);
  auto m = wait_for(w, [](const gui::Model& x) { return x.formulas && x.formulas->scope == "lib"; });
  REQUIRE(m);
  REQUIRE(m->formulas->parts.size() == 1);
  REQUIRE(m->formulas->parts[0].gives.size() == 1);
  CHECK(m->formulas->parts[0].gives[0].claim == "builds(table)");
  CHECK(m->formulas->parts[0].gives[0].trust == "code");
  CHECK(m->formulas->parts[0].gives[0].behind);

  w.confirm_guarantees("lib:table", {"G1"});
  m = wait_for(w, [](const gui::Model& x) { return x.formulas && !x.formulas->parts.empty() && x.formulas->parts[0].gives[0].trust == "human"; });
  REQUIRE(m);
  CHECK_FALSE(m->formulas->parts[0].gives[0].behind);
  CHECK(m->message == "confirmed: lib:table G1");
  CHECK(base::contains(test::read(p.path() / "blocks/lib/block.ksl"), "src=human"));
  // The code beside what the guarantee rests on changed too: only a look at the whole part ends that.
  CHECK(m->formulas->parts[0].behind);
  w.confirm_guarantees("lib:table", {});
  m = wait_for(w, [](const gui::Model& x) { return x.formulas && !x.formulas->parts.empty() && !x.formulas->parts[0].behind; });
  REQUIRE(m);
  CHECK(m->message == "confirmed: lib:table");

  // Another selection, another sheet; the code changes, and the sheet with it.
  r.selected.clear();
  w.set_request(r);
  m = wait_for(w, [](const gui::Model& x) { return x.formulas && x.formulas->scope.empty(); });
  REQUIRE(m);
  CHECK(m->formulas->marked == 1);
  CHECK(m->formulas->stale.empty());
  p.edit("lib/impl/lib.cpp", "return n;", "return n + 1;");
  w.reindex();
  m = wait_for(w, [](const gui::Model& x) { return x.formulas && !x.formulas->stale.empty(); });
  REQUIRE(m);
  CHECK(m->formulas->stale[0] == "lib:table");
}

TEST_CASE("window: a project without a dictionary has no sheet") {
  const auto p = toy("");
  gui::Worker w(p.path(), project::Config{}, [] {});
  gui::Request r;
  r.selected = "lib";
  w.set_request(r);
  const auto m = wait_for(w, [](const gui::Model& x) { return !x.card_text.empty(); });
  REQUIRE(m);
  CHECK_FALSE(m->formulas);
}
