#include <doctest/doctest.h>

#include <cstddef>
#include <memory>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/drift.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/text.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/broken.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;

TEST_CASE("drift: the index stores D issues and marks blocks") {
  Broken p;
  p.edit("blocks/stream/pump/impl/pump.cpp", "#include \"reader.hpp\"", "#include \"reader.hpp\"\n#include \"chain.hpp\"");
  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  auto an = std::make_unique<analysis::CodeAnalyzer>();
  REQUIRE((*idx)->update({false, an.get()}));
  auto snap = (*idx)->snapshot();
  CHECK(snap.block("stream.pump")->status == "drift");
  CHECK(base::contains(analysis::Views(**idx).drift("stream"), "drift E D02 stream.pump blocks/stream/pump/impl/pump.cpp:10 includes dsp.chain api without link"));
  // code_refs were resolved.
  auto q = (*idx)->db().q("SELECT COUNT(*) FROM code_refs WHERE from_block='stream.pump' AND to_block='io.reader'");
  REQUIRE(q.step());
  CHECK(q.i64(0) >= 1);
}

TEST_CASE("drift: the index's issues are what karkas check computed from scratch, in the same order (ADR 0029)") {
  Broken p;
  p.edit("blocks/stream/pump/impl/pump.cpp", "#include \"reader.hpp\"", "#include \"reader.hpp\"\n#include \"chain.hpp\"");
  auto schema = project::load_schema(p.path());
  REQUIRE(schema);
  auto expected = project::check_schema(*schema);
  auto d = analysis::check_drift(*schema);
  expected.insert(expected.end(), d.begin(), d.end());
  REQUIRE_FALSE(expected.empty());

  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  auto an = std::make_unique<analysis::CodeAnalyzer>();
  REQUIRE((*idx)->update({false, an.get()}));
  auto got = (*idx)->issues();
  REQUIRE(got.size() == expected.size());
  for (std::size_t i = 0; i < got.size(); ++i) CHECK(got[i].str() == expected[i].str());
}

TEST_CASE("drift: facts of another analyzer version are not reused (ADR 0029)") {
  struct Versioned final : analysis::ICodeAnalyzer {
    analysis::CodeAnalyzer inner;
    std::string v;
    int analyzed = 0;
    analysis::FileFacts analyze(const analysis::CodeFile& f, std::string_view c) override {
      ++analyzed;
      return inner.analyze(f, c);
    }
    analysis::CheckOutput check(const project::Schema& s, const analysis::IndexFacts& f) override { return inner.check(s, f); }
    [[nodiscard]] std::string version() const override { return v; }
  };
  test::FixtureCopy p("wavkit");
  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  Versioned a;
  a.v = "a";
  REQUIRE((*idx)->update({false, &a}));
  CHECK(a.analyzed > 0);
  a.analyzed = 0;
  REQUIRE((*idx)->update({false, &a}));
  CHECK(a.analyzed == 0);  // same version, nothing changed
  Versioned b;
  b.v = "b";
  auto st = (*idx)->update({false, &b});
  REQUIRE(st);
  CHECK(st->changed);
  CHECK(b.analyzed > 0);  // every file again with the new analyzer
}
