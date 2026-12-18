#include <doctest/doctest.h>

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

TEST_CASE("api from the card: a block with code and no header gets the one its code and its users build with (ADR 0085)") {
  // Test_game: input and window had code and fn lines but no api/; a worker may not write a frozen api/, so the blocks that
  // call them guessed the declarations behind __has_include.
  test::TempDir d{"missing_api"};
  project(d);
  card(d, "input", "kind leaf\nthread main\nout input_state InputState\nfn poll(dt_ms: int) -> InputState\nfn set_keymap(action: int, key_code: string) -> void\nuse shared.types\n");
  test::write(d / "blocks/input/impl/input.cpp",
              "#include \"input.hpp\"\n#include \"types.hpp\"\nnamespace input {\nusing shared_types::InputState;\n"
              "namespace { int helper() { return 1; } }\n"
              "InputState poll(int dt_ms) { return {dt_ms > helper()}; }\nvoid set_keymap(int, std::string) {}\n}\n");
  card(d, "window", "kind leaf\nthread main\nfn launch() -> void\nfn present(int, int, const unsigned char*) -> void\n");
  test::write(d / "blocks/window/impl/window.cpp",
              "#include \"window.hpp\"\nnamespace window {\nvoid launch() {}\nvoid present(int width, int height, const unsigned char* pixels) {}\n}\n");
  card(d, "app", "kind entry\nthread main\ncall window:launch\ncall input:poll\nuse shared.types\n");
  test::write(d / "blocks/app/impl/main.cpp",
              "#include \"input.hpp\"\n#include \"window.hpp\"\nint main() {\n  window::launch();\n  window::present(1, 1, nullptr);\n"
              "  input::set_keymap(1, \"a\");\n  return input::poll(1).jump ? 1 : 0;\n}\n");
  auto r = agents::write_missing_api(load(d));
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK_MESSAGE(r->left.empty(), core::join(r->left, "; "));
  REQUIRE(r->written.size() == 2);
  CHECK(r->written[0] == "blocks/input/api/input.hpp");
  CHECK(r->written[1] == "blocks/window/api/window.hpp");
  const auto window = test::read(d / "blocks/window/api/window.hpp");
  CHECK_MESSAGE(core::contains(window, "void present(int width, int height, const unsigned char* pixels);"), window);  // the code's own words
  const auto input = test::read(d / "blocks/input/api/input.hpp");
  CHECK_MESSAGE(core::contains(input, "#include \"types.hpp\""), input);
  CHECK_MESSAGE(core::contains(input, "using shared_types::InputState;"), input);
  CHECK_MESSAGE(core::contains(input, "#include <string>"), input);
  CHECK_FALSE(core::contains(input, "helper"));

  core::Config cfg;
  agents::TestService svc(d.path(), cfg);
  auto b = svc.build_and_test({});
  REQUIRE_MESSAGE(b, (b ? "" : b.error().message));
  CHECK_MESSAGE(b->build_ok, b->text);
  // Written once: the header is the block's from now on.
  auto again = agents::write_missing_api(load(d));
  REQUIRE(again);
  CHECK(again->written.empty());
}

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
