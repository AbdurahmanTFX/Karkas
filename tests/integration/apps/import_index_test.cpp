// karkas import (docs/adr/0009): existing code → cards with "files", deterministic,
// and the imported schema passes the schema and drift checks right away.
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>

#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/drift.hpp"
#include "kk/analysis/index.hpp"
#include "kk/edit/import.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

// Writes the planned cards the way an approved change would.
void write_cards(const std::filesystem::path& root, const edit::ImportPlan& plan) {
  for (const auto& b : plan.blocks) {
    test::write(root / "blocks" / project::id_to_rel_path(b.id) / "block.ksl", project::write_block(b));
  }
}

}  // namespace

TEST_CASE("import: the imported schema passes the checks and indexes as implemented") {
  test::FixtureCopy p("legacy");
  auto plan = edit::plan_import(p.path(), {.whole = true});
  REQUIRE(plan);
  write_cards(p.path(), *plan);
  auto s = project::load_schema(p.path());
  REQUIRE(s);
  auto issues = project::check_schema(*s);
  for (const auto& i : issues) MESSAGE(i.str());
  CHECK(std::none_of(issues.begin(), issues.end(), [](const project::Issue& i) { return i.severity == 'E'; }));
  auto drift = analysis::check_drift(*s);
  for (const auto& i : drift) MESSAGE(i.str());
  CHECK(drift.empty());

  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  analysis::CodeAnalyzer an;
  REQUIRE((*idx)->update({false, &an}));
  auto snap = (*idx)->snapshot();
  CHECK(snap.block("game.player")->status == "implemented");
  CHECK(snap.block("game")->status == "implemented");

  // Everything is claimed now: a second import finds nothing.
  auto again = edit::plan_import(p.path(), {.whole = true});
  REQUIRE(again);
  CHECK(again->blocks.empty());
}
