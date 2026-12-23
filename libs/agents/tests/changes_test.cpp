#include <doctest/doctest.h>

#include "kk/agents/changes.hpp"
#include "kk/code/import.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("changes: the spec example adds dsp.reverb and a call from dsp.chain (10.7)") {
  test::FixtureCopy p("wavkit");
  auto diff = agents::parse_diff(R"(+ @block dsp.reverb
+ purpose apply Schroeder reverb to frames
+ kind    leaf
+ thread  main
+ fn      process(Frame[]) -> void
+ use     shared.types
+ inv     zero mix leaves samples unchanged
~ @block dsp.chain
+ call    dsp.reverb:process)");
  REQUIRE(diff);
  agents::ChangeStore store(p.path());
  auto c = store.create("orchestrator T-0051", "reverb requested; no existing block provides it", *diff);
  REQUIRE(c);
  CHECK(c->id == "C-0001");
  CHECK(store.load("C-0001")->status.value == "pending");
  auto preview = agents::preview_diff(p.path(), *diff);
  CHECK(core::contains(preview, "+call    dsp.reverb:process"));
  CHECK(core::contains(preview, "--- /dev/null"));
  auto r = agents::apply_diff(p.path(), *diff);
  REQUIRE(r);
  CHECK(r->issues.empty());
  CHECK(r->files.size() == 2);
  auto s = core::load_schema(p.path());
  REQUIRE(s);
  REQUIRE(s->find("dsp.reverb") != nullptr);
  const auto* chain = s->find("dsp.chain");
  REQUIRE(chain->calls.size() == 4);
  CHECK(chain->calls[3].target.str() == "dsp.reverb:process");
  // The card stays canonical: the call sits with the other calls, before use.
  CHECK(core::contains(test::read(p / "blocks/dsp/chain/block.ksl"), "call    dsp.reverb:process\nuse     shared.types"));
  REQUIRE(store.set_status("C-0001", "approved"));
}

TEST_CASE("changes: what is approved is in the cards, its status stays") {
  test::FixtureCopy p("wavkit");
  const agents::ChangeStore store(p.path());
  const auto diff = agents::parse_diff("~ @block mix\n- purpose mix N tracks with per-track gain, clip-safe\n+ purpose sums the tracks into one stream");
  REQUIRE(diff);
  for (int i = 0; i < 2; ++i) REQUIRE(store.create("human", "clearer", *diff));
  REQUIRE(store.set_status("C-0001", "approved"));
  const auto no = store.set_status("C-0001", "rejected");
  REQUIRE_FALSE(no);
  CHECK_MESSAGE(core::contains(no.error().message, "C-0001 is approved"), no.error().message);
  CHECK(store.load("C-0001")->status.value == "approved");
  // One that waits can go either way, and what was rejected stays harmless to reject again.
  REQUIRE(store.set_status("C-0002", "rejected"));
  CHECK(store.set_status("C-0002", "rejected"));
}

TEST_CASE("changes: check_diff runs the checks and writes nothing") {
  test::FixtureCopy p("wavkit");
  auto good = agents::parse_diff("+ @block dsp.reverb\n+ purpose apply reverb to frames\n+ kind leaf\n+ thread main\n"
                                 "+ fn process(Frame[]) -> void\n+ inv zero mix leaves samples unchanged\n");
  REQUIRE(good);
  auto r = agents::check_diff(p.path(), *good);
  REQUIRE(r);
  CHECK(r->issues.empty());
  CHECK(r->files == std::vector<std::string>{"blocks/dsp/reverb/block.ksl"});
  CHECK_FALSE(std::filesystem::exists(p / "blocks/dsp/reverb/block.ksl"));
  // A call to a block that does not exist is reported, nothing is written.
  auto bad = agents::parse_diff("~ @block dsp.chain\n+ call    nowhere.block:run\n");
  REQUIRE(bad);
  auto before = test::read(p / "blocks/dsp/chain/block.ksl");
  auto rb = agents::check_diff(p.path(), *bad);
  REQUIRE(rb);
  CHECK_FALSE(rb->issues.empty());
  CHECK(test::read(p / "blocks/dsp/chain/block.ksl") == before);
}

TEST_CASE("changes: propose_change stores only changes that pass the checks") {
  test::FixtureCopy p("wavkit");
  auto ok = agents::propose_change(p.path(), "mcp", "reverb requested",
                                   "+ @block dsp.reverb\n+ purpose apply reverb to frames\n+ kind leaf\n+ thread main\n"
                                   "+ fn process(Frame[]) -> void\n+ inv zero mix leaves samples unchanged\n");
  REQUIRE_MESSAGE(ok, (ok ? "" : ok.error().str()));
  CHECK(ok->id == "C-0001");
  CHECK(ok->status.value == "pending");
  CHECK_FALSE(std::filesystem::exists(p / "blocks/dsp/reverb/block.ksl"));  // the user approves it
  auto broken = agents::propose_change(p.path(), "mcp", "x", "~ @block dsp.chain\n+ call    nowhere.block:run\n");
  REQUIRE_FALSE(broken);
  CHECK(core::contains(broken.error().message, "breaks the schema checks"));
  CHECK_FALSE(agents::propose_change(p.path(), "mcp", "", "~ @block dsp.chain\n"));  // no reason
  CHECK_FALSE(agents::propose_change(p.path(), "mcp", "nothing", "~ @block dsp.chain\n"));  // changes nothing
  CHECK(agents::ChangeStore(p.path()).list()->size() == 1);
}

TEST_CASE("changes: removals, errors and schema checks before writing") {
  test::FixtureCopy p("wavkit");
  auto rm = agents::parse_diff("~ @block dsp.chain\n- call dsp.echo:process");
  REQUIRE(rm);
  REQUIRE(agents::apply_diff(p.path(), *rm));
  CHECK(core::load_schema(p.path())->find("dsp.chain")->calls.size() == 2);
  CHECK_FALSE(agents::parse_diff("call dsp.x:y"));
  CHECK_FALSE(agents::apply_diff(p.path(), *agents::parse_diff("~ @block nope\n+ note x")));
  CHECK_FALSE(agents::apply_diff(p.path(), *agents::parse_diff("~ @block dsp.chain\n- call dsp.none:process")));
  // A change that breaks the links (E03) writes nothing.
  auto before = test::read(p / "blocks/dsp/chain/block.ksl");
  auto bad = agents::apply_diff(p.path(), *agents::parse_diff("~ @block dsp.chain\n+ call dsp.missing:run"));
  REQUIRE(bad);
  CHECK_FALSE(bad->issues.empty());
  CHECK(bad->issues[0].code == "E03");
  CHECK(test::read(p / "blocks/dsp/chain/block.ksl") == before);
}

TEST_CASE("changes: karkas import goes through a change and applies cleanly") {
  test::FixtureCopy p("legacy");
  auto plan = code::plan_import(p.path());
  REQUIRE(plan);
  agents::ChangeStore store(p.path());
  auto c = store.create("import", "karkas import", plan->diff);
  REQUIRE(c);
  auto loaded = store.load(c->id);  // the change file parses back (files lines included)
  REQUIRE(loaded);
  CHECK(loaded->diff.size() == plan->diff.size());
  CHECK(core::contains(agents::preview_diff(p.path(), loaded->diff), "+files   src/game/hpp/player.hpp src/game/player.cpp"));
  auto r = agents::apply_diff(p.path(), loaded->diff);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  for (const auto& i : r->issues) MESSAGE(i.str());
  CHECK(r->issues.empty());
  CHECK(r->files.size() == 8);
  auto s = core::load_schema(p.path());
  REQUIRE(s);
  CHECK(s->find("game.player")->external());
  CHECK(test::read(p / "src/game/player.cpp").find("Player::Update") != std::string::npos);  // code untouched
}

TEST_CASE("changes: schema first in an imported project - a new block names files it will be written in") {
  test::FixtureCopy p("wavkit");
  // Like a new module of an imported project: code beside the others, not under blocks/.
  auto c = agents::propose_change(p.path(), "mcp", "hit effects",
                                  "+ @block dsp.sparkle\n+ purpose short visual sparkles\n+ kind leaf\n+ thread main\n"
                                  "+ files src/Sparkle.cpp src/Sparkle.h\n+ fn spark(int) -> void\n");
  REQUIRE_MESSAGE(c, (c ? "" : c.error().str()));
  auto applied = agents::apply_diff(p.path(), c->diff);
  REQUIRE(applied);
  CHECK(applied->issues.empty());
  auto s = core::load_schema(p.path());
  REQUIRE(s);
  auto issues = core::check_schema(*s);
  CHECK_FALSE(core::has_errors(issues));
  CHECK(std::any_of(issues.begin(), issues.end(), [](const core::Issue& i) { return i.code == "W07"; }));
}
