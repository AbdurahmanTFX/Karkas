#include <doctest/doctest.h>

#include <memory>
#include <string>

#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/drift.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/text.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/legacy.hpp"

using namespace kk;
using namespace kk::test;

TEST_CASE("imported blocks: schema, index and drift are clean") {
  Legacy p;
  auto s = p.schema();
  auto issues = project::check_schema(s);
  for (const auto& i : issues) MESSAGE(i.str());
  CHECK(issues.empty());  // no E09/E03; no W06 for imported leaves
  auto drift = analysis::check_drift(s);
  for (const auto& i : drift) MESSAGE(i.str());
  CHECK(drift.empty());  // no D02 (links match includes), D04 (Update ↔ update), D06, D08

  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  auto an = std::make_unique<analysis::CodeAnalyzer>();
  REQUIRE((*idx)->update({false, an.get()}));
  auto snap = (*idx)->snapshot();
  for (const char* id : {"game.main", "game.world", "game.player", "game.inventory", "util.camera", "util.math"}) {
    INFO(id);
    REQUIRE(snap.block(id) != nullptr);
    CHECK(snap.block(id)->status == "implemented");
  }
  // Files keep their places; roles come from the extension.
  auto q = (*idx)->db().q("SELECT role FROM files WHERE path='src/game/hpp/world.hpp' AND block='game.world'");
  REQUIRE(q.step());
  CHECK(q.text(0) == "api");
  // Includes between imported blocks were resolved (relative paths).
  auto r = (*idx)->db().q("SELECT COUNT(*) FROM code_refs WHERE from_block='game.player' AND to_block='game.world' AND kind='include'");
  REQUIRE(r.step());
  CHECK(r.i64(0) == 1);
}

TEST_CASE("imported blocks: locate finds the block and the functions of a symptom (code symbols)") {
  Legacy p;
  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  auto an = std::make_unique<analysis::CodeAnalyzer>();
  REQUIRE((*idx)->update({false, an.get()}));
  auto text = analysis::Views(**idx).locate("I cannot walk onto some tiles of the island");
  INFO(text);
  auto first = text.find("1. ");
  REQUIRE(first != std::string::npos);
  CHECK(text.substr(first, 14) == "1. game.world ");
  CHECK(base::contains(text, "symbols "));
  CHECK(base::contains(text, "src/game/"));
}
