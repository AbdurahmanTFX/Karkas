#include <doctest/doctest.h>

#include <algorithm>

#include "kk/code/drift.hpp"
#include "kk/code/gen.hpp"
#include "kk/core/text.hpp"
#include "kk/test/support.hpp"
#include "kk/test/page.hpp"

using namespace kk;
using namespace kk::test;

TEST_CASE("drift D03: JSDoc typedefs declare the types of a script, an unknown one is a warning there (ADR 0086)") {
  Web w("javascript");
  test::write(w.d / "blocks/shared/types/types.js", "/**\n * @typedef {Object} Texts\n * @property {string} id\n */\n");
  test::write(w.d / "blocks/content/content.js", "export function texts() { return []; }\n");
  test::write(w.d / "blocks/ui/gallery/gallery.js", "export function render(root, items) {}\n");
  CHECK(w.issues("D03").empty());
  test::write(w.d / "blocks/shared/types/types.js", "// nothing yet\n");
  const auto d = w.issues("D03");
  REQUIRE_FALSE(d.empty());
  for (const auto& i : d) CHECK_MESSAGE(i.severity == 'W', i.str());
}

TEST_CASE("drift D08: outside C/C++ any test of a block counts (ADR 0086)") {
  Web w;
  test::write(w.d / "blocks/content/tests/unit/content.test.js", "require('../../content.js');\n");
  const auto d = w.issues("D08");
  CHECK(std::none_of(d.begin(), d.end(), [](const core::Issue& i) { return i.block == "content"; }));
  CHECK(std::any_of(d.begin(), d.end(), [](const core::Issue& i) { return i.block == "ui.gallery"; }));
}

TEST_CASE("drift D04: a classic script is asked only whether the name of a card's function is in it at all (ADR 0086)") {
  Web w;
  test::write(w.d / "blocks/content/content.js",
              "/** @typedef {{id: string}} Texts */\nvar content = (function () {\n  function texts() { return []; }\n  return { texts: texts };\n})();\n");
  CHECK(w.issues("D04").empty());
  test::write(w.d / "blocks/content/content.js", "/** @typedef {{id: string}} Texts */\nvar content = { all: [] };  // texts come later\n");
  const auto d = w.issues("D04");
  REQUIRE(d.size() == 1);
  CHECK(d[0].block == "content");
  CHECK_MESSAGE(core::contains(d[0].message, "texts() -> Texts"), d[0].message);
}
