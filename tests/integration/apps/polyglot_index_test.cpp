// Projects in languages other than C/C++ (docs/adr/0051): import, facts, drift and status.
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <memory>

#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/drift.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/import.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/polyglot.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;

namespace {

void write_cards(const std::filesystem::path& root, const edit::ImportPlan& plan) {
  for (const auto& b : plan.blocks) test::write(root / "blocks" / project::id_to_rel_path(b.id) / "block.ksl", project::write_block(b));
}

}  // namespace

TEST_CASE("polyglot: the imported schema checks clean, indexes as implemented and keeps imports as drift") {
  Polyglot p;
  auto plan = edit::plan_import(p.path(), {.whole = true});
  REQUIRE(plan);
  write_cards(p.path(), *plan);
  auto s = project::load_schema(p.path());
  REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
  auto issues = project::check_schema(*s);
  for (const auto& i : issues) MESSAGE(i.str());
  CHECK(std::none_of(issues.begin(), issues.end(), [](const project::Issue& i) { return i.severity == 'E'; }));
  auto drift = analysis::check_drift(*s);
  for (const auto& i : drift) MESSAGE(i.str());
  CHECK(drift.empty());  // no D06 for tools/gen.ts (not a project language) or the test program

  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  auto an = std::make_unique<analysis::CodeAnalyzer>();
  REQUIRE((*idx)->update({false, an.get()}));
  auto snap = (*idx)->snapshot();
  for (const char* id : {"app.mixer", "app.ring", "scripts.run", "lib.common"}) {
    INFO(id);
    REQUIRE(snap.block(id) != nullptr);
    CHECK(snap.block(id)->status == "implemented");
  }
  auto r = (*idx)->db().q("SELECT COUNT(*) FROM code_refs WHERE from_block='app.mixer' AND to_block='app.ring' AND kind='import'");
  REQUIRE(r.step());
  CHECK(r.i64(0) == 1);

  // Without its link the import of app.ring is D02, and a card fn the code lacks is D04.
  auto card = test::read(p.path() / "blocks" / "app" / "mixer" / "block.ksl");
  card = base::replace_all(card, "call    app.ring:push\n", "");
  card += "fn      reset() -> void\n";
  test::write(p.path() / "blocks" / "app" / "mixer" / "block.ksl", card);
  auto s2 = project::load_schema(p.path());
  REQUIRE(s2);
  auto d2 = analysis::check_drift(*s2);
  for (const auto& i : d2) MESSAGE(i.str());
  CHECK(std::any_of(d2.begin(), d2.end(), [](const project::Issue& i) {
    return i.code == "D02" && i.block == "app.mixer" && base::contains(i.message, "imports app.ring");
  }));
  CHECK(std::any_of(d2.begin(), d2.end(), [](const project::Issue& i) { return i.code == "D04" && base::contains(i.message, "reset"); }));
}

TEST_CASE("polyglot: an imported block of data only is implemented") {
  Polyglot p;
  test::write(p.path() / "conf" / "idle.conf", "timeout = 600\n");
  test::write(p.path() / "blocks" / "idle" / "block.ksl",
              "@block idle\npurpose idle timeouts of the session\nkind    leaf\nthread  any\nfiles   conf/idle.conf\ninv     the lock comes at 10 minutes\n");
  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  auto an = std::make_unique<analysis::CodeAnalyzer>();
  REQUIRE((*idx)->update({false, an.get()}));
  auto snap = (*idx)->snapshot();
  REQUIRE(snap.block("idle") != nullptr);
  CHECK(snap.block("idle")->status == "implemented");
}
