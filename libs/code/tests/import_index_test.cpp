// karkas import (docs/adr/0009): existing code → cards with "files", deterministic,
// and the imported schema passes the schema and drift checks right away.
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>

#include "kk/code/analyzer.hpp"
#include "kk/code/drift.hpp"
#include "kk/code/import.hpp"
#include "kk/core/project_files.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/index/index.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

// Writes the planned cards the way an approved change would.
void write_cards(const std::filesystem::path& root, const code::ImportPlan& plan) {
  for (const auto& b : plan.blocks) {
    test::write(root / "blocks" / core::id_to_rel_path(b.id) / "block.ksl", core::write_block(b));
  }
}

}  // namespace

TEST_CASE("import: the imported schema passes the checks and indexes as implemented") {
  test::FixtureCopy p("legacy");
  auto plan = code::plan_import(p.path());
  REQUIRE(plan);
  write_cards(p.path(), *plan);
  auto s = core::load_schema(p.path());
  REQUIRE(s);
  auto issues = core::check_schema(*s);
  for (const auto& i : issues) MESSAGE(i.str());
  CHECK(std::none_of(issues.begin(), issues.end(), [](const core::Issue& i) { return i.severity == 'E'; }));
  auto drift = code::check_drift(*s);
  for (const auto& i : drift) MESSAGE(i.str());
  CHECK(drift.empty());

  auto idx = index::Index::open(p.path());
  REQUIRE(idx);
  code::CodeAnalyzer an;
  REQUIRE((*idx)->update({false, &an}));
  auto snap = (*idx)->snapshot();
  CHECK(snap.block("game.player")->status == "implemented");
  CHECK(snap.block("game")->status == "implemented");

  // Everything is claimed now: a second import finds nothing.
  auto again = code::plan_import(p.path());
  REQUIRE(again);
  CHECK(again->blocks.empty());
}
