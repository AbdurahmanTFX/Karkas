#include <doctest/doctest.h>

#include <filesystem>
#include <string>

#include "kk/agents/api_edit.hpp"
#include "kk/agents/testing.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

void card(const test::TempDir& d, const std::string& id, const std::string& text) {
  test::write(d / ("blocks/" + core::replace_all(id, ".", "/") + "/block.ksl"), "@block " + id + "\npurpose p\n" + text);
}

void project(const test::TempDir& d) {
  test::write(d / "project.ksl", "@project game\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  card(d, "shared", "kind group\n");
  card(d, "shared.types", "kind shared\nthread any\nout input_state InputState\n");
  test::write(d / "blocks/shared/types/api/types.hpp", "#pragma once\nnamespace shared_types { struct InputState { bool jump = false; }; }\n");
}

core::Schema load(const test::TempDir& d) {
  auto s = core::load_schema(d.path());
  REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
  return *s;
}

}  // namespace

TEST_CASE("api from the card: the card's types when the code does not define the function yet") {
  test::TempDir d{"missing_api_card"};
  project(d);
  card(d, "hud", "kind leaf\nthread main\nfn show(text: string, values: vector<int>) -> bool\nfn state() -> InputState\nuse shared.types\n");
  test::write(d / "blocks/hud/impl/hud.cpp", "namespace hud { int count = 0; }\n");
  auto r = agents::write_missing_api(load(d));
  REQUIRE(r);
  REQUIRE_MESSAGE(r->written.size() == 1, core::join(r->left, "; "));
  const auto h = test::read(d / "blocks/hud/api/hud.hpp");
  CHECK_MESSAGE(core::contains(h, "namespace hud {"), h);
  CHECK_MESSAGE(core::contains(h, "bool show(std::string text, std::vector<int> values);"), h);
  CHECK_MESSAGE(core::contains(h, "InputState state();"), h);
  CHECK(core::contains(h, "#include <vector>"));
}

TEST_CASE("api from the card: what the program cannot write is left with the reason, and nothing else is touched") {
  test::TempDir d{"missing_api_left"};
  project(d);
  card(d, "a", "kind leaf\nthread main\nfn f(x: Mystery) -> void\n");
  test::write(d / "blocks/a/impl/a.cpp", "int a_anchor = 0;\n");
  card(d, "b", "kind leaf\nthread main\nfn f() -> void\n");
  test::write(d / "blocks/b/impl/b.cpp", "struct B { void f(); };\nvoid B::f() {}\n");  // a class: its shape is not on the card
  card(d, "c", "kind leaf\nthread main\nfn f() -> void\n");
  test::write(d / "blocks/c/api/other.hpp", "#pragma once\nvoid f();\n");
  test::write(d / "blocks/c/impl/c.cpp", "void f() {}\n");
  card(d, "design", "kind leaf\nthread main\nfn f() -> void\n");  // no code yet: the architect writes its api/
  card(d, "app", "kind entry\nthread main\n");
  test::write(d / "blocks/app/impl/main.cpp", "int main() {}\n");
  auto r = agents::write_missing_api(load(d));
  REQUIRE(r);
  CHECK_MESSAGE(r->written.empty(), core::join(r->written, "; "));
  REQUIRE(r->left.size() == 2);
  CHECK_MESSAGE(core::contains(r->left[0], "a: "), r->left[0]);
  CHECK_MESSAGE(core::contains(r->left[0], "Mystery"), r->left[0]);
  CHECK_MESSAGE(core::contains(r->left[1], "b: "), r->left[1]);
  CHECK_FALSE(std::filesystem::exists(d / "blocks/c/api/c.hpp"));
  CHECK_FALSE(std::filesystem::exists(d / "blocks/design/api"));
}
