#include <doctest/doctest.h>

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
