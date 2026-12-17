#include <doctest/doctest.h>

#include "kk/core/paths.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/team.hpp"
#include "kk/core/text.hpp"
#include "kk/test/support.hpp"

using namespace kk::core;

TEST_CASE("team: team.ksl round trip and the rules of assignments (ADR 0065)") {
  kk::test::FixtureCopy p{"wavkit"};
  auto schema = load_schema(p.path());
  REQUIRE(schema);
  Team t;
  t.project = "wavkit";
  t.organizer = "host";
  t.members = {{"alice", "owner"}, {"bob", "owner"}, {"carol", "observer"}};
  REQUIRE(assign_block(t, *schema, "dsp.echo", "alice"));
  CHECK_FALSE(assign_block(t, *schema, "dsp", "bob"));           // holds dsp.echo
  CHECK_FALSE(assign_block(t, *schema, "dsp.echo", "bob"));      // the same block
  CHECK_FALSE(assign_block(t, *schema, "shared.types", "bob"));  // shared stays with the organizer
  CHECK_FALSE(assign_block(t, *schema, "shared", "bob"));        // a group holding shared blocks too
  CHECK_FALSE(assign_block(t, *schema, "app", "bob"));           // entry
  CHECK_FALSE(assign_block(t, *schema, "io", "carol"));          // observes only
  CHECK_FALSE(assign_block(t, *schema, "io", "dave"));           // not a member
  CHECK_FALSE(assign_block(t, *schema, "no.such", "bob"));
  REQUIRE(assign_block(t, *schema, "io", "bob"));
  REQUIRE(save_team(p.path(), t));
  auto back = load_team(p.path());
  REQUIRE(back);
  REQUIRE(back->has_value());
  CHECK((*back)->organizer == "host");
  CHECK((*back)->members.size() == 3);
  REQUIRE((*back)->assignments.size() == 2);
  CHECK((*back)->assignment_of("io.reader")->member == "bob");
  CHECK((*back)->assignment_of("mix") == nullptr);
  CHECK(check_team(**back, *schema).empty());
  auto broken = **back;
  broken.assignments.push_back({"dsp", "bob", ""});
  auto issues = check_team(broken, *schema);
  REQUIRE(issues.size() == 1);
  CHECK(issues[0].code == "E13");
}

TEST_CASE("team: the boundary of a subtree, its hash and the files of a workspace") {
  kk::test::FixtureCopy p{"wavkit"};
  auto schema = load_schema(p.path());
  REQUIRE(schema);
  auto dsp = boundary_of(*schema, "dsp");
  CHECK(dsp.own == std::vector<std::string>{"dsp", "dsp.chain", "dsp.echo", "dsp.gain", "dsp.lowpass"});
  CHECK(dsp.exported == std::vector<std::string>{"dsp.chain"});  // mix reads its out port
  CHECK(dsp.foreign == std::vector<std::string>{"shared.types", "stream.ring"});
  CHECK(dsp.context == std::vector<std::string>{"shared", "stream"});
  auto echo = boundary_of(*schema, "dsp.echo");
  CHECK(echo.exported == std::vector<std::string>{"dsp.echo"});  // dsp.chain calls it
  CHECK(echo.context == std::vector<std::string>{"dsp", "shared"});

  auto proj = projection_of(*schema, dsp);
  CHECK(proj.write == std::vector<std::string>{"blocks/dsp"});
  CHECK(may_write(proj, "blocks/dsp/gain/impl/gain.cpp"));
  CHECK_FALSE(may_write(proj, "blocks/dsp/chain/api/chain.hpp"));      // frozen: exported api
  CHECK_FALSE(may_write(proj, "blocks/dsp/chain/tests/contract/x.cpp"));
  CHECK_FALSE(may_write(proj, "blocks/mix/impl/mix.cpp"));
  CHECK_FALSE(may_write(proj, "blocks/dspx/a.cpp"));
  auto has = [&](const std::string& f) { return std::find(proj.read.begin(), proj.read.end(), f) != proj.read.end(); };
  CHECK(has("project.ksl"));
  CHECK(has("blocks/stream/ring/block.ksl"));
  CHECK(has("blocks/stream/block.ksl"));
  CHECK_FALSE(has("blocks/mix/block.ksl"));  // a consumer outside is not given
  CHECK(contains(projection_json(dsp, proj), "\"exported\": [\"dsp.chain\"]"));

  // The hash follows the exported blocks only.
  const auto before = dsp.hash;
  auto gain = read_file(p.path() / "blocks/dsp/gain/block.ksl");
  REQUIRE(write_file(p.path() / "blocks/dsp/gain/block.ksl", *gain + "inv     an internal promise\n"));
  CHECK(boundary_of(*load_schema(p.path()), "dsp").hash == before);
  auto chain = read_file(p.path() / "blocks/dsp/chain/block.ksl");
  REQUIRE(write_file(p.path() / "blocks/dsp/chain/block.ksl", *chain + "inv     a new promise to mix\n"));
  CHECK(boundary_of(*load_schema(p.path()), "dsp").hash != before);
}

TEST_CASE("team: the workspace manifest round trip") {
  Workspace w{"wavkit", "alice", {"dsp.echo"}, {"shared.types"}, "9c1e2d4", {{"dsp.echo", "a3f9c2"}}};
  auto back = parse_workspace(write_workspace(w), "workspace.ksl");
  REQUIRE_MESSAGE(back, (back ? "" : back.error().str()));
  CHECK(back->member == "alice");
  CHECK(back->own == w.own);
  CHECK(back->boundary == w.boundary);
}
