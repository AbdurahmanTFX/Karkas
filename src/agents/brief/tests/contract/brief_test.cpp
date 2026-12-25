#include <doctest/doctest.h>

#include "kk/agents/brief.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/own_folders.hpp"
#include "kk/test/support.hpp"
#include "kk/test/scripted.hpp"

using namespace kk;

namespace {

struct BriefRig {
  test::FixtureCopy p{"wavkit"};
  project::Schema schema;
  std::unique_ptr<analysis::Index> idx;
  BriefRig() {
    auto s = project::load_schema(p.path());
    REQUIRE(s);
    schema = std::move(*s);
    auto i = analysis::Index::open(p.path());
    REQUIRE(i);
    idx = std::move(*i);
    REQUIRE(idx->update());
  }
};

void git(const std::filesystem::path& dir, std::vector<std::string> args) {
  std::vector<std::string> argv = {"git", "-C", dir.string(), "-c", "user.name=t", "-c", "user.email=t@t"};
  argv.insert(argv.end(), args.begin(), args.end());
  auto r = base::run({argv, dir, std::chrono::seconds(30)});
  REQUIRE(r);
  REQUIRE_MESSAGE(r->ok(), r->output);
}

}  // namespace

TEST_CASE("brief: everything Karkas knows about the block, [fill] lines for the delegating model") {
  BriefRig rig;
  auto cfg = test::test_config();
  auto b = agents::make_brief(rig.p.path(), rig.schema, cfg, rig.idx->snapshot(), {}, "dsp.chain");
  REQUIRE_MESSAGE(b, (b ? "" : b.error().str()));
  INFO(*b);
  CHECK(b->starts_with("# Brief for karkas-cheap (m-cheap) — block dsp.chain"));
  CHECK(base::contains(*b, "Task: [fill:"));
  CHECK(base::contains(*b, "Spec: [fill:"));
  CHECK(base::contains(*b, "Done when: [fill:"));
  CHECK(base::contains(*b, "blocks/dsp/chain/impl/"));                        // files to change
  CHECK(base::contains(*b, "- an empty chain passes frames through unchanged"));  // guarantees
  CHECK(base::contains(*b, "dsp.gain [blocks/dsp/gain/api/]: process(Frame[]) -> void"));  // api it may use
  CHECK(base::contains(*b, "stream.ring"));                                   // data input supplier
  CHECK(base::contains(*b, "kk_run_tests dsp.chain"));
  CHECK(base::contains(*b, "Do not touch"));
  CHECK(base::contains(*b, "Project rules:"));
  auto t = agents::make_brief(rig.p.path(), rig.schema, cfg, rig.idx->snapshot(), {}, "dsp.chain", "add a bypass switch");
  CHECK(base::contains(*t, "Task: add a bypass switch"));
  CHECK_FALSE(base::contains(*b, "What its parts guarantee"));
  // With formulas (docs/adr/0095): what others rely on, without how it is done inside.
  test::write(rig.p / "words.ksl", "@words wavkit\ntype samples \"the numbers of a sound\"\n");
  const auto card = rig.p / "blocks/dsp/chain/block.ksl";
  test::write(card, test::read(card) + "part chain\ngive chain.G1 computes(samples) ev=process\ngive chain.G2 keeps(samples) kind=impl ev=process\n");
  const auto s = project::load_schema(rig.p.path());
  REQUIRE(s);
  const auto f = agents::make_brief(rig.p.path(), *s, cfg, rig.idx->snapshot(), {}, "dsp.chain");
  REQUIRE(f);
  CHECK(base::contains(*f, "What its parts guarantee"));
  CHECK(base::contains(*f, "  chain.G1 computes(samples)\n"));
  CHECK_FALSE(base::contains(*f, "chain.G2"));
  CHECK_FALSE(agents::make_brief(rig.p.path(), rig.schema, cfg, rig.idx->snapshot(), {}, "dsp"));  // a group
  CHECK_FALSE(agents::make_brief(rig.p.path(), rig.schema, cfg, rig.idx->snapshot(), {}, "nowhere"));
}

TEST_CASE("review: guarantees, changes inside and outside the block, the diff, issues") {
  BriefRig rig;
  git(rig.p.path(), {"init", "-q"});
  git(rig.p.path(), {"add", "-A"});
  git(rig.p.path(), {"commit", "-q", "-m", "start"});
  auto impl = rig.p / "blocks/dsp/chain/impl/chain.cpp";
  test::write(impl, test::read(impl) + "// reviewed change\n");
  test::write(rig.p / "blocks/mix/impl/mix.cpp", test::read(rig.p / "blocks/mix/impl/mix.cpp") + "// stray\n");
  auto r = agents::make_review(rig.p.path(), rig.schema, rig.idx->snapshot(), "dsp.chain");
  REQUIRE(r);
  INFO(*r);
  CHECK(base::contains(*r, "[ ] an empty chain passes frames through unchanged"));
  CHECK(base::contains(*r, "blocks/dsp/chain/impl/chain.cpp"));
  CHECK(base::contains(*r, "Outside this block — justify or undo:\n  blocks/mix/impl/mix.cpp"));
  CHECK(base::contains(*r, "+// reviewed change"));
  CHECK_FALSE(base::contains(*r, "+// stray"));  // the diff is the block's own
  CHECK(base::contains(*r, "Issues of the block"));
  CHECK(base::contains(*r, "Accept only if"));
}

TEST_CASE("brief: the folders of a block are named as the project calls them, with the files in them (T-0019, ADR 0100)") {
  test::FixtureCopy p("wavkit");
  test::give_own_folders(p.path());
  const auto schema = project::load_schema(p.path());
  REQUIRE(schema);
  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  REQUIRE((*idx)->update());
  const auto b = agents::make_brief(p.path(), *schema, test::test_config(), (*idx)->snapshot(), {}, "dsp.chain");
  REQUIRE_MESSAGE(b, (b ? "" : b.error().str()));
  CHECK_MESSAGE(base::contains(*b, "src/dsp/chain/code/chain.cpp"), *b);
  CHECK_MESSAGE(base::contains(*b, "dsp.gain [src/dsp/gain/include/]: process(Frame[]) -> void"), *b);
  const auto usual = test::usual_folders(*b);
  CHECK_MESSAGE(usual.empty(), usual);

  // What Karkas writes itself (the probe) is no stray change of the subagent there either.
  git(p.path(), {"init", "-q"});
  git(p.path(), {"add", "-A"});
  git(p.path(), {"commit", "-q", "-m", "start"});
  test::write(p / "src/shared/probe/include/probe.hpp", "// written anew by Karkas\n");
  test::write(p / "src/mix/code/mix.cpp", "// stray\n");
  const auto r = agents::make_review(p.path(), *schema, (*idx)->snapshot(), "dsp.chain");
  REQUIRE(r);
  CHECK_MESSAGE(base::contains(*r, "src/mix/code/mix.cpp"), *r);
  CHECK_FALSE_MESSAGE(base::contains(*r, "shared/probe"), *r);
}
