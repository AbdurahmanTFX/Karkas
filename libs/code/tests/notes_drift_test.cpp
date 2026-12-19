#include <doctest/doctest.h>

#include "kk/code/drift.hpp"
#include "kk/code/init.hpp"
#include "kk/code/notes.hpp"
#include "kk/core/notes.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("notes: a note made in Karkas is no leaf of code - no drift checks (contract tests, api)") {
  test::TempDir d{"vault_drift"};
  test::write(d / "project.ksl", "@project vault\nlang notes\n");
  test::write(d / "blocks/idea/block.ksl", "@block idea\npurpose Идея\nkind leaf\n");
  test::write(d / "blocks/idea/note.txt", "текст\n");
  auto s = core::load_schema(d.path());
  REQUIRE(s);
  CHECK(code::check_drift(*s).empty());
}
