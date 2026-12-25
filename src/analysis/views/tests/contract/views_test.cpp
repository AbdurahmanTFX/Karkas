#include <doctest/doctest.h>
#include <fmt/format.h>

#include <algorithm>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/text.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/test/own_folders.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

// wavkit with recorded state: every leaf passing except stream.ring (1 contract test
// failing), plus a probe run on the pump -> ring link (as in 4.7).
struct ViewFixture {
  test::FixtureCopy p{"wavkit"};
  std::unique_ptr<analysis::Index> idx;
  ViewFixture() {
    test::write(p / ".karkas/probes/run1.jsonl",
                "{\"link\":\"stream.pump->stream.ring\",\"metric\":\"fill\",\"v\":0}\n"
                "{\"link\":\"stream.pump->stream.ring\",\"metric\":\"fill\",\"v\":8192}\n"
                "{\"link\":\"stream.pump->stream.ring\",\"metric\":\"fill\",\"v\":3238}\n");
    auto schema = project::load_schema(p.path());
    REQUIRE(schema);
    auto files = analysis::collect_code_files(*schema);
    std::vector<project::TestResult> results;
    for (const auto& b : schema->blocks) {
      if (!b.has_code()) continue;
      project::TestResult r;
      r.block = b.id;
      r.code_hash = analysis::block_test_hash(*schema, files, b.id);
      r.contract = {static_cast<int>(b.invs.size()), static_cast<int>(b.invs.size())};
      if (b.id == "stream.ring") {
        r.contract = {2, 3};
        r.failures = {"contract: never loses or duplicates frames, including at wraparound"};
      }
      if (r.contract.total == 0) r.unit = {1, 1};
      results.push_back(r);
    }
    REQUIRE(project::StateStore(p.path()).record_tests(results));
    auto i = analysis::Index::open(p.path());
    REQUIRE(i);
    idx = std::move(*i);
    REQUIRE(idx->update());
  }
};

void check_golden(const std::string& name, const std::string& text) {
  CHECK_MESSAGE(test::matches_golden(name, text), "golden mismatch for " << name << ":\n" << text);
}

}  // namespace

TEST_CASE("views: L0 overview matches golden and stays within 800 tokens") {
  ViewFixture f;
  auto v = analysis::Views(*f.idx).overview();
  check_golden("views/wavkit_L0.txt", v);
  CHECK(base::estimate_tokens(v) <= 800);
  CHECK(base::contains(v, "stream  group  move frames from reader thread to processing (2)"));
  CHECK(base::contains(v, "FAIL 1"));
  CHECK(base::contains(v, "-data->"));
  CHECK_FALSE(base::contains(v, "shared"));  // use links and shared blocks hidden (3.7)
}

TEST_CASE("views: L0 with use links shows the shared group") {
  ViewFixture f;
  auto v = analysis::Views(*f.idx).overview({true});
  CHECK(base::contains(v, "shared"));
  CHECK(base::contains(v, "-use->"));
}

TEST_CASE("views: L1 of groups match golden and stay within 600 tokens") {
  ViewFixture f;
  for (const char* id : {"stream", "dsp", "io"}) {
    auto v = analysis::Views(*f.idx).view(id, 1);
    REQUIRE(v);
    check_golden(std::string("views/wavkit_L1_") + id + ".txt", *v);
    CHECK(base::estimate_tokens(*v) <= 600);
  }
  auto s = analysis::Views(*f.idx).view("stream", 1);
  CHECK(base::contains(*s, "--- external"));
  CHECK(base::contains(*s, "--- probes"));
  CHECK(base::contains(*s, "stream.pump->stream.ring fill min=0 avg=3810 max=8192 anomaly=min0"));
}

TEST_CASE("views: L2 of leaves match golden and stay within 1200 tokens") {
  ViewFixture f;
  for (const char* id : {"stream.ring", "dsp.chain", "io.reader"}) {
    auto v = analysis::Views(*f.idx).view(id, 2);
    REQUIRE(v);
    check_golden(std::string("views/wavkit_L2_") + id + ".txt", *v);
    CHECK(base::estimate_tokens(*v) <= 1200);
  }
  auto ring = analysis::Views(*f.idx).view("stream.ring", 2);
  CHECK(base::contains(*ring, "--- neighbors"));
  CHECK(base::contains(*ring, "stream.pump"));
  CHECK(base::contains(*ring, "dsp.chain"));
  CHECK(base::contains(*ring, "status=failing"));
}

TEST_CASE("views: status, children and group of a leaf") {
  ViewFixture f;
  auto st = analysis::Views(*f.idx).status();
  REQUIRE(st);
  CHECK(base::contains(*st, "stream.ring  FAIL 1"));
  auto one = analysis::Views(*f.idx).status("stream.ring");
  REQUIRE(one);
  CHECK(base::contains(*one, "tests stream.ring contract 2/3"));
  CHECK(base::contains(*one, "fail contract: never loses"));
  auto kids = analysis::Views(*f.idx).children("dsp");
  REQUIRE(kids);
  CHECK(kids->starts_with("dsp.chain"));
}

TEST_CASE("views: locate ranks the blocks of a symptom by ids, purposes and file names") {
  ViewFixture f;
  auto text = analysis::Views(*f.idx).locate("crackle after a few seconds: the ring buffer wraps around badly");
  INFO(text);
  CHECK(text.starts_with("@locate "));
  auto first = text.find("1. ");
  REQUIRE(first != std::string::npos);
  CHECK(text.substr(first, 16) == "1. stream.ring  ");
  CHECK(base::contains(text, "files "));
  CHECK(base::contains(analysis::Views(*f.idx).locate("the the and"), "(no words to look for)"));
  CHECK(base::contains(analysis::Views(*f.idx).locate("zzzz qqqq"), "(no block matches"));
  CHECK(std::count(text.begin(), text.end(), '\n') <= 1 + 5 * 4);  // compact: at most 5 blocks
}

TEST_CASE("views: status marks stale results and old failures, and tells the state of the api (ADR 0020)") {
  ViewFixture f;
  // A linked block's api changes after the recorded run: the ring's results go stale.
  auto api = f.p / "blocks/stream/pump/api/pump.hpp";
  test::write(api, test::read(api) + "\n// changed after the test run\n");
  REQUIRE(f.idx->update());
  auto one = analysis::Views(*f.idx).status("stream.ring");
  REQUIRE(one);
  CHECK(base::contains(*one, "tests stream.ring stale (the code or a linked api/ changed since this run"));
  CHECK(base::contains(*one, "old fail contract: never loses"));
  CHECK_FALSE(base::contains(*one, "\nfail contract"));
  // Nothing frozen in this fixture: no api line; after a freeze of another block the ring's
  // api reads as unfrozen, its own freeze as frozen.
  CHECK_FALSE(base::contains(*one, "api frozen"));
  REQUIRE(project::StateStore(f.p.path()).freeze_api("stream.pump", "x"));
  REQUIRE(f.idx->update());
  CHECK(base::contains(*analysis::Views(*f.idx).status("stream.ring"), "api unfrozen by an approved change, already in line with its card"));
  CHECK(base::contains(*analysis::Views(*f.idx).status("stream.pump"), "api frozen (declarations are the contract; its worker may tune values of constants and add new constants"));
  // A card that names a fn the api does not declare yet (D04): the api is behind its card.
  struct D04Analyzer final : analysis::ICodeAnalyzer {
    analysis::FileFacts analyze(const analysis::CodeFile&, std::string_view) override { return {}; }
    analysis::CheckOutput check(const project::Schema&, const analysis::IndexFacts&) override {
      analysis::CheckOutput o;
      o.issues.push_back(project::Issue{"D04", 'E', "stream.ring", "fn reset() of the card is not declared in api/", {}});
      return o;
    }
  } d04;
  REQUIRE(f.idx->update({false, &d04}));
  CHECK(base::contains(*analysis::Views(*f.idx).status("stream.ring"), "api unfrozen by an approved change and behind its card"));
  // Other parameter counts (D04 W): api/ may be the right side (a defaulted parameter), so it is
  // not called behind (T-0013 of flappy-karkas).
  struct D04Params final : analysis::ICodeAnalyzer {
    analysis::FileFacts analyze(const analysis::CodeFile&, std::string_view) override { return {}; }
    analysis::CheckOutput check(const project::Schema&, const analysis::IndexFacts&) override {
      analysis::CheckOutput o;
      o.issues.push_back(project::Issue{"D04", 'W', "stream.ring", "fn push takes 1 parameter(s) in the card but 2 in api/", {}});
      return o;
    }
  } params;
  REQUIRE(f.idx->update({true, &params}));  // full: nothing changed on disk, the analyzer did
  auto st = *analysis::Views(*f.idx).status("stream.ring");
  CHECK_FALSE(base::contains(st, "behind its card"));
  CHECK(base::contains(st, "api/ and its card differ (fn push takes 1 parameter(s) in the card but 2 in api/)"));
}

TEST_CASE("views: locate orders equally scored blocks by how much the schema depends on them (ADR 0058)") {
  ViewFixture f;
  auto text = analysis::Views(*f.idx).locate("frames");
  INFO(text);
  // io.reader, shared.types, stream.pump and stream.ring score the same; every code block uses shared.types.
  auto first = text.find("1. ");
  REQUIRE(first != std::string::npos);
  CHECK(text.substr(first, 16) == "1. shared.types ");
}

TEST_CASE("views: locate shows the pins of a block it finds (ADR 0059)") {
  ViewFixture f;
  const auto* schema = f.idx->schema();
  REQUIRE(schema != nullptr);
  project::PinEntry pin;
  pin.text = "ring: never allocate after start";
  REQUIRE(project::add_pin(*schema, "stream.ring", pin));
  auto text = analysis::Views(*f.idx).locate("crackle after a few seconds: the ring buffer wraps around badly");
  INFO(text);
  CHECK(base::contains(text, "   pinned 1: ring: never allocate after start"));
}

TEST_CASE("search and locate index note file contents in notes projects (BUG-04)") {
  test::TempDir dir("notes_fts");
  test::write(dir / "project.ksl", "@project kb\nlang    notes\n");
  test::write(dir / "probability_stats.txt", "Условная вероятность и формула Байеса для апостериорного распределения.\n");
  test::write(dir / "blocks/probability_stats/block.ksl",
              "@block probability_stats\npurpose probability_stats\nkind    leaf\nfiles   probability_stats.txt\n");
  auto idx = analysis::Index::open(dir.path());
  REQUIRE(idx);
  REQUIRE((*idx)->update({true}));
  auto s = analysis::Views(**idx).search("Байеса");
  CHECK(base::contains(s, "probability_stats"));
  CHECK(base::contains(s, "[Байеса]"));
  auto loc = analysis::Views(**idx).locate("Байеса");
  CHECK(base::contains(loc, "probability_stats"));
}

TEST_CASE("views: many call lines of a card are told as one, with how many blocks they go to") {
  ViewFixture f;
  const auto card = f.p / "blocks/stream/ring/block.ksl";
  auto text = test::read(card);
  std::string calls;
  for (int i = 0; i < 15; ++i) calls += fmt::format("call    stream.pump:function_{:02}\ncall    dsp.chain:function_{:02}\n", i, i);
  text.insert(text.find("hist "), calls);
  test::write(card, text);
  const auto view = analysis::Views(*f.idx).view("stream.ring", 2);
  REQUIRE(view);
  CHECK_MESSAGE(base::contains(*view, "\ncall    (30 calls of 2 blocks;"), *view);
}

TEST_CASE("views: the lines of a formula are counted, not shown (ADR 0095)") {
  ViewFixture f;
  const auto before = analysis::Views(*f.idx).view("stream.ring", 2);
  REQUIRE(before);
  const auto card = f.p / "blocks/stream/ring/block.ksl";
  auto text = test::read(card);
  text.insert(text.find("hist "), "part    main ring.cpp\npart    other\ngive    main.G1 keeps(order)\ngive    main.G2 keeps(frames)\nneed    main.A1 keeps(clock)\n");
  test::write(card, text);
  const auto after = analysis::Views(*f.idx).view("stream.ring", 2);
  REQUIRE(after);
  CHECK(base::contains(*after, "\nformula 2 parts, 2 guarantees, 1 need\n"));
  CHECK_FALSE(base::contains(*after, "keeps(order)"));
  auto without = *after;
  without.erase(without.find("formula "), std::string("formula 2 parts, 2 guarantees, 1 need\n").size());
  CHECK(without == *before);
}

TEST_CASE("views: the status of a block names the folder of the interfaces as the project calls it (T-0019, ADR 0100)") {
  ViewFixture f;
  test::give_own_folders(f.p.path());
  const auto header = f.p / "src/stream/pump/include/pump.hpp";
  test::write(header, test::read(header) + "\n// changed after the test run\n");
  REQUIRE(project::StateStore(f.p.path()).freeze_api("stream.pump", "x"));
  struct Behind final : analysis::ICodeAnalyzer {
    analysis::FileFacts analyze(const analysis::CodeFile&, std::string_view) override { return {}; }
    analysis::CheckOutput check(const project::Schema&, const analysis::IndexFacts&) override {
      analysis::CheckOutput o;
      o.issues.push_back(project::Issue{"D04", 'E', "stream.ring", "fn reset() of the card is not declared in include/", {}});
      return o;
    }
  } behind;
  REQUIRE(f.idx->update({true, &behind}));
  const auto st = analysis::Views(*f.idx).status("stream.ring");
  REQUIRE(st);
  CHECK_MESSAGE(base::contains(*st, "a linked include/ changed since this run"), *st);
  CHECK_MESSAGE(base::contains(*st, "the card names what include/ lacks): its worker brings include/ in line"), *st);
  const auto usual = test::usual_folders(*st);
  CHECK_MESSAGE(usual.empty(), usual);
}
