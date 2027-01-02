#include <doctest/doctest.h>

#include <algorithm>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/team.hpp"
#include "kk/test/own_folders.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("team: team.ksl round trip and the rules of assignments (ADR 0065)") {
  kk::test::FixtureCopy p{"wavkit"};
  auto schema = project::load_schema(p.path());
  REQUIRE(schema);
  project::Team t;
  t.project = "wavkit";
  t.organizer = "host";
  t.members = {{"alice", "owner"}, {"bob", "owner"}, {"carol", "observer"}};
  REQUIRE(project::assign_block(t, *schema, "dsp.echo", "alice"));
  CHECK_FALSE(project::assign_block(t, *schema, "dsp", "bob"));           // holds dsp.echo
  CHECK_FALSE(project::assign_block(t, *schema, "dsp.echo", "bob"));      // the same block
  CHECK_FALSE(project::assign_block(t, *schema, "shared.types", "bob"));  // shared stays with the organizer
  CHECK_FALSE(project::assign_block(t, *schema, "shared", "bob"));        // a group holding shared blocks too
  CHECK_FALSE(project::assign_block(t, *schema, "app", "bob"));           // entry
  CHECK_FALSE(project::assign_block(t, *schema, "io", "carol"));          // observes only
  CHECK_FALSE(project::assign_block(t, *schema, "io", "dave"));           // not a member
  CHECK_FALSE(project::assign_block(t, *schema, "no.such", "bob"));
  REQUIRE(project::assign_block(t, *schema, "io", "bob"));
  REQUIRE(project::save_team(p.path(), t));
  auto back = project::load_team(p.path());
  REQUIRE(back);
  REQUIRE(back->has_value());
  CHECK((*back)->organizer == "host");
  CHECK((*back)->members.size() == 3);
  REQUIRE((*back)->assignments.size() == 2);
  CHECK((*back)->assignment_of("io.reader")->member == "bob");
  CHECK((*back)->assignment_of("mix") == nullptr);
  CHECK(project::check_team(**back, *schema).empty());
  auto broken = **back;
  broken.assignments.push_back({"dsp", "bob", ""});
  auto issues = project::check_team(broken, *schema);
  REQUIRE(issues.size() == 1);
  CHECK(issues[0].code == "E13");
}

TEST_CASE("team: a name team.ksl cannot hold is refused when it is given (T-0044)") {
  const kk::test::TempDir d{"team_names"};
  project::Team good;
  good.project = "toy";
  good.organizer = "host";
  good.members = {{"alice", "owner"}, {"Аня", "observer"}, {"ann-b.c_d@x", "owner"}};
  REQUIRE(project::save_team(d.path(), good));
  for (const std::string name : {"Ann B", " ann", "", "a\nmember eve", "\"ann\"", "#ann", "ann\t"}) {
    CAPTURE(name);
    auto member = good, organizer = good;
    member.members.push_back({name, "owner"});
    organizer.organizer = name;
    for (const auto& t : {member, organizer}) {
      const auto r = project::save_team(d.path(), t);
      const auto back = project::load_team(d.path());
      REQUIRE(back);
      if (r) {  // then it is there as it was given
        CHECK((*back)->organizer == t.organizer);
        CHECK((*back)->members.size() == t.members.size());
        CHECK((*back)->members.back().name == t.members.back().name);
      } else {
        CHECK(kk::base::contains(r.error().message, "one word"));
        CHECK((*back)->members.size() == 3);
      }
      REQUIRE(project::save_team(d.path(), good));
    }
  }
  auto blank = good;
  blank.project = "my toy";  // the window takes the name of the project, or of its folder
  REQUIRE(project::save_team(d.path(), blank));
  const auto read = project::load_team(d.path());
  REQUIRE(read);
  CHECK((*read)->organizer == "host");
  REQUIRE(project::save_team(d.path(), good));
  auto two = good;
  two.members.push_back({"Ann B", "owner"});
  CHECK_FALSE(project::save_team(d.path(), two));
}

TEST_CASE("team: the boundary of a subtree, its hash and the files of a workspace") {
  kk::test::FixtureCopy p{"wavkit"};
  auto schema = project::load_schema(p.path());
  REQUIRE(schema);
  auto dsp = project::boundary_of(*schema, "dsp");
  CHECK(dsp.own == std::vector<std::string>{"dsp", "dsp.chain", "dsp.echo", "dsp.gain", "dsp.lowpass"});
  CHECK(dsp.exported == std::vector<std::string>{"dsp.chain"});  // mix reads its out port
  CHECK(dsp.foreign == std::vector<std::string>{"shared.types", "stream.ring"});
  CHECK(dsp.context == std::vector<std::string>{"shared", "stream"});
  auto echo = project::boundary_of(*schema, "dsp.echo");
  CHECK(echo.exported == std::vector<std::string>{"dsp.echo"});  // dsp.chain calls it
  CHECK(echo.context == std::vector<std::string>{"dsp", "shared"});

  auto proj = project::projection_of(*schema, dsp);
  CHECK(proj.write == std::vector<std::string>{"blocks/dsp"});
  CHECK(project::may_write(proj, "blocks/dsp/gain/impl/gain.cpp"));
  CHECK_FALSE(project::may_write(proj, "blocks/dsp/chain/api/chain.hpp"));      // frozen: exported api
  CHECK_FALSE(project::may_write(proj, "blocks/dsp/chain/tests/contract/x.cpp"));
  CHECK_FALSE(project::may_write(proj, "blocks/mix/impl/mix.cpp"));
  CHECK_FALSE(project::may_write(proj, "blocks/dspx/a.cpp"));
  auto has = [&](const std::string& f) { return std::find(proj.read.begin(), proj.read.end(), f) != proj.read.end(); };
  CHECK(has("project.ksl"));
  CHECK(has("blocks/stream/ring/block.ksl"));
  CHECK(has("blocks/stream/block.ksl"));
  CHECK_FALSE(has("blocks/mix/block.ksl"));  // a consumer outside is not given
  CHECK(base::contains(project::projection_json(dsp, proj), "\"exported\": [\"dsp.chain\"]"));

  // The hash follows the exported blocks only.
  const auto before = dsp.hash;
  auto gain = base::read_file(p.path() / "blocks/dsp/gain/block.ksl");
  REQUIRE(base::write_file(p.path() / "blocks/dsp/gain/block.ksl", *gain + "inv     an internal promise\n"));
  CHECK(project::boundary_of(*project::load_schema(p.path()), "dsp").hash == before);
  auto chain = base::read_file(p.path() / "blocks/dsp/chain/block.ksl");
  REQUIRE(base::write_file(p.path() / "blocks/dsp/chain/block.ksl", *chain + "inv     a new promise to mix\n"));
  CHECK(project::boundary_of(*project::load_schema(p.path()), "dsp").hash != before);
}

TEST_CASE("team: the workspace manifest round trip") {
  project::Workspace w{"wavkit", "alice", {"dsp.echo"}, {"shared.types"}, "9c1e2d4", {{"dsp.echo", "a3f9c2"}}};
  auto back = project::parse_workspace(project::write_workspace(w), "workspace.ksl");
  REQUIRE_MESSAGE(back, (back ? "" : back.error().str()));
  CHECK(back->member == "alice");
  CHECK(back->own == w.own);
  CHECK(back->boundary == w.boundary);
}

TEST_CASE("team: the boundary of a subtree knows the folders of a block as the project calls them (T-0019, ADR 0100)") {
  kk::test::FixtureCopy p{"wavkit"};
  kk::test::give_own_folders(p.path());
  auto schema = project::load_schema(p.path());
  REQUIRE(schema);
  const auto dsp = project::boundary_of(*schema, "dsp");
  const auto proj = project::projection_of(*schema, dsp);
  CHECK(project::may_write(proj, "src/dsp/gain/code/gain.cpp"));
  CHECK_FALSE(project::may_write(proj, "src/dsp/chain/include/chain.hpp"));  // frozen: others build on it
  CHECK_FALSE(project::may_write(proj, "src/dsp/chain/checks/contract/x.cpp"));
  CHECK(std::ranges::contains(proj.read, "src/stream/ring/include/ring.hpp"));  // what the subtree builds on
  const auto header = p / "src/dsp/chain/include/chain.hpp";
  kk::test::write(header, kk::test::read(header) + "// changed\n");
  CHECK(project::boundary_of(*schema, "dsp").hash != dsp.hash);
}
