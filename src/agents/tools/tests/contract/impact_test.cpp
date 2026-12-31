// removal_impact (ADR 0053): what breaks when a block or a link is removed, as a dry run.
#include <doctest/doctest.h>

#include <chrono>
#include <string>
#include <thread>

#include "kk/agents/schema_tools.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

struct Wavkit : test::FixtureCopy {
  analysis::CodeAnalyzer an;
  std::unique_ptr<analysis::Index> idx;
  Wavkit() : FixtureCopy("wavkit") {
    auto i = analysis::Index::open(path());
    REQUIRE(i);
    idx = std::move(*i);
    REQUIRE(idx->update({false, &an}));
  }
  std::string impact(std::string_view target, std::string_view kind = "") {
    auto r = analysis::Views(*idx).removal_impact(target, kind, &an);
    REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
    return *r;
  }
};

// The diff lines of the answer, as kk_propose_change takes them.
std::string diff_of(const std::string& answer) {
  auto from = answer.find("change that removes it");
  REQUIRE(from != std::string::npos);
  std::string out;
  for (const auto& l : base::split(answer.substr(answer.find('\n', from) + 1), '\n')) {
    if (l.starts_with("verdict:")) break;
    out += std::string(base::trim(l)) + "\n";
  }
  return out;
}

}  // namespace

TEST_CASE("removal_impact: a block names the links cut, the code outside that uses it and the change that removes it") {
  Wavkit p;
  const auto card = test::read(p / "blocks/dsp/chain/block.ksl");
  auto out = p.impact("dsp.gain");
  MESSAGE(out);
  CHECK(out.starts_with("@impact remove dsp.gain (dry run: nothing is changed)\n"));
  CHECK(base::contains(out, "call dsp.chain -> dsp.gain:process  declared in dsp.chain blocks/dsp/chain/block.ksl:"));
  CHECK(base::contains(out, "use dsp.gain -> shared.types  goes with it"));
  CHECK(base::contains(out, "blocks/dsp/chain/impl/chain.cpp: 4 include"));
  CHECK(base::contains(out, "blocks/app/impl/compose.cpp: "));
  CHECK(base::contains(out, "  - @block dsp.gain\n  ~ @block dsp.chain\n  - call    dsp.gain:process\n"));
  CHECK(base::contains(out, "verdict: breaks: 6 code references outside; the change edits the card of dsp.chain\n"));
  // Not news of the change: CMakeLists.txt is written again on approval, the block's own files go with it.
  CHECK_FALSE(base::contains(out, "D07"));
  CHECK_FALSE(base::contains(out, "D06"));
  // A dry run: the card is as it was, and the diff is one kk_propose_change takes.
  CHECK(test::read(p / "blocks/dsp/chain/block.ksl") == card);
  CHECK(edit::check_proposal(p.path(), diff_of(out)));
}

TEST_CASE("removal_impact: a link shows the drift its removal makes") {
  Wavkit p;
  auto out = p.impact("dsp.chain->dsp.gain");
  MESSAGE(out);
  CHECK(out.starts_with("@impact remove links dsp.chain -> dsp.gain (dry run: nothing is changed)\n"));
  CHECK(base::contains(out, "links removed 1:\n  call dsp.chain -> dsp.gain:process  declared blocks/dsp/chain/block.ksl:"));
  CHECK(base::contains(out, "blocks/dsp/chain/impl/chain.cpp:4: E D02 dsp.chain: includes dsp.gain api without link"));
  CHECK(base::contains(out, "verdict: breaks: 2 new errors, 1 new warning; the change edits the card of dsp.chain\n"));
  CHECK(base::contains(out, "W D02 app: uses dsp.gain, the card has no link"));  // no line leads to it any more, only the program makes it (ADR 0123)
  CHECK(edit::check_proposal(p.path(), diff_of(out)));

  // A data link keeps the consumer's in port, without its source.
  auto data = p.impact("io.reader->stream.pump", "data");
  CHECK(base::contains(data, "data io.reader:frames -> stream.pump:src"));
  CHECK(base::contains(data, "  - in      src Frame[] from=io.reader:frames link=data via=direct\n  + in      src Frame[] link=data via=direct\n"));
  CHECK(base::contains(data, "E D02 stream.pump: includes io.reader api without link"));
}

TEST_CASE("removal_impact: a block nothing uses is safe") {
  Wavkit p;
  test::write(p / "blocks/extra/block.ksl", "@block extra\npurpose a leaf nobody uses yet\nkind    leaf\nthread  main\nuse     shared.types\n"
                                            "inv     it does nothing\n");
  REQUIRE(p.idx->update({false, &p.an}));
  auto out = p.impact("extra");
  MESSAGE(out);
  CHECK(base::contains(out, "removes 1 block, 0 code files (0 lines)\n"));
  CHECK_FALSE(base::contains(out, "new issues"));
  CHECK(base::contains(out, "  - @block extra\n"));
  CHECK(base::contains(out, "verdict: safe, nothing else breaks\n"));
}

TEST_CASE("removal_impact: unknown targets and missing links are errors that say why") {
  Wavkit p;
  auto unknown = analysis::Views(*p.idx).removal_impact("nope", "", &p.an);
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().message == "unknown block 'nope'");
  auto reverse = analysis::Views(*p.idx).removal_impact("dsp.gain->dsp.chain", "", &p.an);
  REQUIRE_FALSE(reverse);
  CHECK(reverse.error().message == "no link dsp.gain -> dsp.chain (there is dsp.chain -> dsp.gain)");
  auto kind = analysis::Views(*p.idx).removal_impact("dsp.chain->dsp.gain", "use", &p.an);
  REQUIRE_FALSE(kind);
  CHECK(kind.error().message == "no use link dsp.chain -> dsp.gain");
  CHECK_FALSE(analysis::Views(*p.idx).removal_impact("root", "", &p.an));
  CHECK_FALSE(analysis::Views(*p.idx).removal_impact("dsp.gain", "wire", &p.an));
  // Without an analyzer only the cards are checked, and the answer says so.
  auto cards = analysis::Views(*p.idx).removal_impact("dsp.gain");
  REQUIRE(cards);
  CHECK(base::contains(*cards, "code not checked (no analyzer): only the cards\n"));
}

TEST_CASE("removal_impact: the orchestrator has the tool, a navigator does not") {
  Wavkit p;
  agents::SchemaCallbacks cb;
  cb.analyzer = &p.an;
  agents::SchemaToolHost orch(*p.idx, agents::Role::Orchestrator, "root", cb);
  auto has = [](const std::vector<agents::Tool>& tools) {
    return std::any_of(tools.begin(), tools.end(), [](const agents::Tool& t) { return t.name == "removal_impact"; });
  };
  CHECK(has(orch.tools()));
  auto r = orch.call({"1", "removal_impact", R"({"target":"dsp.gain"})"});
  CHECK_FALSE(r.is_error);
  CHECK(base::contains(r.content, "blocks/dsp/chain/impl/chain.cpp: 4 include"));
  agents::SchemaToolHost nav(*p.idx, agents::Role::Navigator, "dsp", {});
  CHECK_FALSE(has(nav.tools()));
}

TEST_CASE("schema tools: tests and another agent are no time of the one that waits for them (ADR 0100)") {
  Wavkit p;
  const std::chrono::milliseconds works{30};
  agents::SchemaCallbacks cb;
  cb.run_tests = [&](const std::string&) {
    std::this_thread::sleep_for(works);
    return std::string("tests ok\n");
  };
  cb.ask = [&](const std::string& b, const std::string&) { return cb.run_tests(b); };
  agents::SchemaToolHost orch(*p.idx, agents::Role::Orchestrator, "root", cb);
  CHECK(orch.call({"1", "run_tests", R"({"block":"dsp.gain"})"}).held >= works);
  CHECK(orch.call({"2", "ask", R"({"block":"dsp.gain","question":"?"})"}).held >= works);
  CHECK(orch.call({"3", "view", R"({"block":"dsp.gain"})"}).held.count() == 0);
}
