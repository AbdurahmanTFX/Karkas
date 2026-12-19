#include <doctest/doctest.h>

#include "kk/analysis/drift.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("notes: a note made in Karkas is no leaf of code - no drift checks (contract tests, api)") {
  test::TempDir d{"vault_drift"};
  test::write(d / "project.ksl", "@project vault\nlang notes\n");
  test::write(d / "blocks/idea/block.ksl", "@block idea\npurpose Идея\nkind leaf\n");
  test::write(d / "blocks/idea/note.txt", "текст\n");
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  CHECK(analysis::check_drift(*s).empty());
}
