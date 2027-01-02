#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("changes: the spec example adds dsp.reverb and a call from dsp.chain (10.7)") {
  test::FixtureCopy p("wavkit");
  auto diff = edit::parse_diff(R"(+ @block dsp.reverb
+ purpose apply Schroeder reverb to frames
+ kind    leaf
+ thread  main
+ fn      process(Frame[]) -> void
+ use     shared.types
+ inv     zero mix leaves samples unchanged
~ @block dsp.chain
+ call    dsp.reverb:process)");
  REQUIRE(diff);
  edit::ChangeStore store(p.path());
  auto c = store.create("orchestrator T-0051", "reverb requested; no existing block provides it", *diff);
  REQUIRE(c);
  CHECK(c->id == "C-0001");
  CHECK(store.load("C-0001")->status.value == "pending");
  auto preview = edit::preview_diff(p.path(), *diff);
  CHECK(base::contains(preview, "+call    dsp.reverb:process"));
  CHECK(base::contains(preview, "--- /dev/null"));
  auto r = edit::apply_diff(p.path(), *diff);
  REQUIRE(r);
  CHECK(r->issues.empty());
  CHECK(r->files.size() == 2);
  auto s = project::load_schema(p.path());
  REQUIRE(s);
  REQUIRE(s->find("dsp.reverb") != nullptr);
  const auto* chain = s->find("dsp.chain");
  REQUIRE(chain->calls.size() == 4);
  CHECK(chain->calls[3].target.str() == "dsp.reverb:process");
  // The card stays canonical: the call sits with the other calls, before use.
  CHECK(base::contains(test::read(p / "blocks/dsp/chain/block.ksl"), "call    dsp.reverb:process\nuse     shared.types"));
  REQUIRE(store.set_status("C-0001", "approved"));
}

TEST_CASE("changes: what is approved is in the cards, its status stays (T-0015)") {
  test::FixtureCopy p("wavkit");
  const edit::ChangeStore store(p.path());
  const auto diff = edit::parse_diff("~ @block mix\n- purpose mix N tracks with per-track gain, clip-safe\n+ purpose sums the tracks into one stream");
  REQUIRE(diff);
  for (int i = 0; i < 2; ++i) REQUIRE(store.create("human", "clearer", *diff));
  REQUIRE(store.set_status("C-0001", "approved"));
  const auto no = store.set_status("C-0001", "rejected");
  REQUIRE_FALSE(no);
  CHECK_MESSAGE(base::contains(no.error().message, "C-0001 is approved"), no.error().message);
  CHECK(store.load("C-0001")->status.value == "approved");
  // One that waits can go either way, and what was rejected stays harmless to reject again.
  REQUIRE(store.set_status("C-0002", "rejected"));
  CHECK(store.set_status("C-0002", "rejected"));
}

TEST_CASE("changes: check_diff runs the checks and writes nothing") {
  test::FixtureCopy p("wavkit");
  auto good = edit::parse_diff("+ @block dsp.reverb\n+ purpose apply reverb to frames\n+ kind leaf\n+ thread main\n"
                                 "+ fn process(Frame[]) -> void\n+ inv zero mix leaves samples unchanged\n");
  REQUIRE(good);
  auto r = edit::check_diff(p.path(), *good);
  REQUIRE(r);
  CHECK(r->issues.empty());
  CHECK(r->files == std::vector<std::string>{"blocks/dsp/reverb/block.ksl"});
  CHECK_FALSE(std::filesystem::exists(p / "blocks/dsp/reverb/block.ksl"));
  // A call to a block that does not exist is reported, nothing is written.
  auto bad = edit::parse_diff("~ @block dsp.chain\n+ call    nowhere.block:run\n");
  REQUIRE(bad);
  auto before = test::read(p / "blocks/dsp/chain/block.ksl");
  auto rb = edit::check_diff(p.path(), *bad);
  REQUIRE(rb);
  CHECK_FALSE(rb->issues.empty());
  CHECK(test::read(p / "blocks/dsp/chain/block.ksl") == before);
}

TEST_CASE("changes: propose_change stores only changes that pass the checks") {
  test::FixtureCopy p("wavkit");
  auto ok = edit::propose_change(p.path(), "mcp", "reverb requested",
                                   "+ @block dsp.reverb\n+ purpose apply reverb to frames\n+ kind leaf\n+ thread main\n"
                                   "+ fn process(Frame[]) -> void\n+ inv zero mix leaves samples unchanged\n");
  REQUIRE_MESSAGE(ok, (ok ? "" : ok.error().str()));
  CHECK(ok->id == "C-0001");
  CHECK(ok->status.value == "pending");
  CHECK_FALSE(std::filesystem::exists(p / "blocks/dsp/reverb/block.ksl"));  // the user approves it
  auto broken = edit::propose_change(p.path(), "mcp", "x", "~ @block dsp.chain\n+ call    nowhere.block:run\n");
  REQUIRE_FALSE(broken);
  CHECK(base::contains(broken.error().message, "breaks the schema checks"));
  CHECK_FALSE(edit::propose_change(p.path(), "mcp", "", "~ @block dsp.chain\n"));  // no reason
  CHECK_FALSE(edit::propose_change(p.path(), "mcp", "nothing", "~ @block dsp.chain\n"));  // changes nothing
  CHECK(edit::ChangeStore(p.path()).list()->size() == 1);
}

TEST_CASE("changes: removals, errors and schema checks before writing") {
  test::FixtureCopy p("wavkit");
  auto rm = edit::parse_diff("~ @block dsp.chain\n- call dsp.echo:process");
  REQUIRE(rm);
  REQUIRE(edit::apply_diff(p.path(), *rm));
  CHECK(project::load_schema(p.path())->find("dsp.chain")->calls.size() == 2);
  CHECK_FALSE(edit::parse_diff("call dsp.x:y"));
  CHECK_FALSE(edit::apply_diff(p.path(), *edit::parse_diff("~ @block nope\n+ note x")));
  CHECK_FALSE(edit::apply_diff(p.path(), *edit::parse_diff("~ @block dsp.chain\n- call dsp.none:process")));
  // A change that breaks the links (E03) writes nothing.
  auto before = test::read(p / "blocks/dsp/chain/block.ksl");
  auto bad = edit::apply_diff(p.path(), *edit::parse_diff("~ @block dsp.chain\n+ call dsp.missing:run"));
  REQUIRE(bad);
  CHECK_FALSE(bad->issues.empty());
  CHECK(bad->issues[0].code == "E03");
  CHECK(test::read(p / "blocks/dsp/chain/block.ksl") == before);
}

TEST_CASE("changes: schema first in an imported project - a new block names files it will be written in") {
  test::FixtureCopy p("wavkit");
  // Like a new module of an imported project: code beside the others, not under blocks/.
  auto c = edit::propose_change(p.path(), "mcp", "hit effects",
                                  "+ @block dsp.sparkle\n+ purpose short visual sparkles\n+ kind leaf\n+ thread main\n"
                                  "+ files src/Sparkle.cpp src/Sparkle.h\n+ fn spark(int) -> void\n");
  REQUIRE_MESSAGE(c, (c ? "" : c.error().str()));
  auto applied = edit::apply_diff(p.path(), c->diff);
  REQUIRE(applied);
  CHECK(applied->issues.empty());
  auto s = project::load_schema(p.path());
  REQUIRE(s);
  auto issues = project::check_schema(*s);
  CHECK_FALSE(project::has_errors(issues));
  CHECK(std::any_of(issues.begin(), issues.end(), [](const project::Issue& i) { return i.code == "W07"; }));
}

TEST_CASE("changes: a function that others call is not taken away or altered without a word (ADR 0123)") {
  test::FixtureCopy p("wavkit");
  const auto broken = [&](const std::string& text) {
    const auto diff = edit::parse_diff(text);
    REQUIRE(diff);
    const auto s = project::load_schema(p.path());
    REQUIRE(s);
    return edit::breaks_callers(*s, *diff);
  };
  const std::string told = "dsp.gain:process is called by dsp.chain";
  CHECK(broken("~ @block dsp.gain\n- fn      process(Frame[]) -> void\n+ fn      process(Frame[], float) -> void\n") == told);
  CHECK(broken("- @block dsp.gain\n") == told);
  CHECK(broken("~ @block dsp.gain\n+ inv     zero in is zero out\n- fn      set_gain(float) -> void\n").empty());  // nobody calls that one
  CHECK(broken("~ @block dsp.gain\n- fn      process(Frame[]) -> void\n+ fn process( Frame[] ) -> void\n").empty());  // the same function
  CHECK(broken("~ @block dsp.gain\n- fn      process(Frame[]) -> void\n~ @block dsp.chain\n- call    dsp.gain:process\n").empty());  // its caller goes along
  CHECK(broken("+ @block dsp.wide\n+ purpose p\n+ kind leaf\n+ fn go() -> void\n").empty());
}

TEST_CASE("changes: what waits already is not proposed a second time (ADR 0123)") {
  test::FixtureCopy p("wavkit");
  const std::string diff = "~ @block dsp.gain\n+ inv     silence stays silence\n";
  const auto first = edit::propose_change(p.path(), "mcp", "a guarantee", diff);
  REQUIRE_MESSAGE(first, (first ? "" : first.error().str()));
  const auto second = edit::propose_change(p.path(), "human", "said in other words", diff);
  REQUIRE_FALSE(second);
  CHECK_MESSAGE(base::contains(second.error().message, first->id + " proposes this already"), second.error().message);
  edit::ChangeStore store(p.path());
  CHECK(store.list()->size() == 1);
  REQUIRE(store.set_status(first->id, "rejected"));
  CHECK(edit::propose_change(p.path(), "mcp", "after all", diff));  // that one does not wait any more
}
