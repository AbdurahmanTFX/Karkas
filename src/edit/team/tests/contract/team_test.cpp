#include <doctest/doctest.h>

#include <chrono>
#include <nlohmann/json.hpp>

#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/team.hpp"
#include "kk/project/model.hpp"
#include "kk/project/remarks.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/team.hpp"
#include "kk/project/tickets.hpp"
#include "kk/test/support.hpp"

using namespace kk;
namespace fs = std::filesystem;

namespace {

std::string git(const fs::path& dir, std::vector<std::string> args, const std::string& who = "o") {
  std::vector<std::string> argv = {"git", "-C", dir.string(), "-c", "user.name=" + who, "-c", "user.email=" + who + "@t"};
  argv.insert(argv.end(), args.begin(), args.end());
  base::RunOptions o;
  o.argv = std::move(argv);
  o.cwd = dir;
  o.timeout = std::chrono::seconds(60);
  auto r = base::run(o);
  REQUIRE(r);
  REQUIRE_MESSAGE(r->ok(), r->output);
  return std::string(base::trim(r->output));
}

void append(const fs::path& file, const std::string& text) {
  auto old = base::read_file(file).value_or("");
  REQUIRE(base::write_file(file, old + text));
}

}  // namespace

TEST_CASE("team: a workspace goes out, the member's work comes back to integration, a bad bundle is refused (ADR 0065)") {
  test::FixtureCopy p{"wavkit"};
  test::TempDir out{"team_ws"};
  const fs::path root = p.path();
  auto schema = project::load_schema(root);
  REQUIRE(schema);
  project::Team t;
  t.project = "wavkit";
  t.organizer = "host";
  t.members = {{"alice", "owner"}};
  REQUIRE(project::assign_block(t, *schema, "dsp", "alice"));
  REQUIRE(project::save_team(root, t));
  git(root, {"init", "-q"});
  git(root, {"add", "-A"});
  git(root, {"commit", "-q", "-m", "start"});

  // A ticket the descent delegated to alice, and a remark on her block.
  project::TicketStore store(root);
  auto ticket = store.create(project::TicketKind::Feature, "human", "make the gain smoother", {});
  REQUIRE(ticket);
  REQUIRE(store.append(ticket->id, project::TrailEntry{.level = 2, .role = "delegate", .attrs = {{"at", "dsp"}, {"to", "alice"}}}));
  REQUIRE(store.set_status(ticket->id, project::TicketStatus::Delegated));
  auto remark = project::add_remark(root, project::Remark{.block = "dsp.gain", .by = "host", .text = "check the ramp"});
  REQUIRE(remark);
  git(root, {"add", "-A"});
  git(root, {"commit", "-q", "-m", "a delegated ticket"});

  const fs::path ws = out.path() / "alice";
  auto e = edit::export_workspace(root, "alice", ws);
  REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
  CHECK(e->own_files > 0);
  CHECK(fs::exists(ws / "blocks/dsp/gain/block.ksl"));
  CHECK(fs::exists(ws / "blocks/stream/ring/api/ring.hpp"));  // read-only neighbour
  CHECK_FALSE(fs::exists(ws / "blocks/mix"));                 // not given
  CHECK_FALSE(fs::exists(ws / "blocks/stream/ring/impl"));    // a neighbour's code is not given
  CHECK(fs::exists(ws / ".karkas/workspace.ksl"));
  CHECK_FALSE(edit::export_workspace(root, "alice", ws));  // not empty any more
  CHECK_FALSE(edit::submit_workspace(ws, {}));             // nothing committed yet

  CHECK(fs::exists(project::TicketStore(ws).file(ticket->id)));  // the delegated ticket went with it
  CHECK(fs::exists(ws / ".karkas/remarks" / (remark->id + ".ksl")));

  // Good work: a change inside the member's blocks, the answer to the remark, the ticket closed.
  append(ws / "blocks/dsp/gain/impl/gain.cpp", "// faster\n");
  REQUIRE(base::write_file(ws / "blocks/dsp/gain/impl/мягкий звук.cpp", "// soft\n"));  // git puts such a name in quotes (T-0037)
  REQUIRE(project::reply_remark(ws, remark->id, "alice", "done in the ramp", "resolved"));
  REQUIRE(project::TicketStore(ws).set_status(ticket->id, project::TicketStatus::Closed));
  git(ws, {"add", "-A"}, "alice");
  git(ws, {"commit", "-q", "-m", "gain: faster"}, "alice");
  auto good = edit::submit_workspace(ws, out.path() / "good.kkbundle");
  REQUIRE_MESSAGE(good, (good ? "" : good.error().str()));
  CHECK(good->second == 1);
  {
    test::TempDir scratch{"team_verify"};
    const test::Env trace("GIT_TRACE", "1");  // git may say more than it is asked for
    auto v = edit::verify_bundle(root, good->first, scratch.path());
    REQUIRE_MESSAGE(v, (v ? "" : v.error().str()));
    CHECK_MESSAGE(v->ok(), edit::verdict_text(*v));
    CHECK(v->changed.size() == 4);
    auto commit = edit::accept_bundle(root, *v, scratch.path());
    REQUIRE_MESSAGE(commit, (commit ? "" : commit.error().str()));
  }
  CHECK(git(root, {"log", "-1", "--format=%an", "integration"}) == "alice");
  CHECK(base::contains(git(root, {"show", "integration:blocks/dsp/gain/impl/gain.cpp"}), "// faster"));
  CHECK(git(root, {"show", "integration:blocks/dsp/gain/impl/мягкий звук.cpp"}) == "// soft");
  CHECK(base::contains(git(root, {"show", "integration:.karkas/remarks/" + remark->id + ".ksl"}), "done in the ramp"));
  CHECK(git(root, {"status", "--porcelain"}).empty());  // the organizer's files and index untouched
  CHECK_FALSE(base::contains(base::read_file(root / "blocks/dsp/gain/impl/gain.cpp").value_or(""), "// faster"));

  // Bad work: a frozen api of the boundary and a file outside the member's blocks.
  append(ws / "blocks/dsp/chain/api/chain.hpp", "// changed\n");
  REQUIRE(base::write_file(ws / "blocks/mix/hack.cpp", "x\n"));
  git(ws, {"add", "-A"}, "alice");
  git(ws, {"commit", "-q", "-m", "bad"}, "alice");
  auto bad = edit::submit_workspace(ws, out.path() / "bad.kkbundle");
  REQUIRE(bad);
  test::TempDir scratch{"team_verify_bad"};
  auto v = edit::verify_bundle(root, bad->first, scratch.path());
  REQUIRE(v);
  CHECK_FALSE(v->ok());
  const auto json = edit::verdict_json(*v);
  CHECK(base::contains(json, "frozen (the boundary): blocks/dsp/chain/api/chain.hpp"));
  CHECK(base::contains(json, "outside the member's blocks: blocks/mix/hack.cpp"));
  CHECK(base::contains(json, "the boundary of dsp changed"));
  CHECK_FALSE(edit::accept_bundle(root, *v, scratch.path()));
}

TEST_CASE("team: the verdict is JSON whatever letters the names of the files have (T-0037)") {
  edit::Verdict v;
  v.member = "alice";
  v.changed = {{'A', "a\tb \"c\".cpp"}, {'M', "\xff.cpp"}, {'D', "звук.cpp"}};
  v.violations = {"outside the member's blocks: a\nb.cpp"};
  const auto j = nlohmann::json::parse(edit::verdict_json(v), nullptr, false);
  REQUIRE(j.is_object());
  CHECK(j["ok"] == false);
  CHECK(j["member"] == "alice");
  CHECK(j["errors"] == 0);
  CHECK(j["changed"] == nlohmann::json{"A a\tb \"c\".cpp", "M \xEF\xBF\xBD.cpp", "D звук.cpp"});
  CHECK(j["violations"] == nlohmann::json{"outside the member's blocks: a\nb.cpp"});
  CHECK(j["warnings"] == nlohmann::json::array());
}

TEST_CASE("team: a member gives part of their blocks on, and the work climbs back to the organizer (ADR 0069)") {
  test::FixtureCopy p{"wavkit"};
  test::TempDir out{"team_nested"};
  const fs::path root = p.path();
  auto schema = project::load_schema(root);
  REQUIRE(schema);
  project::Team t;
  t.project = "wavkit";
  t.members = {{"alice", "owner"}};
  REQUIRE(project::assign_block(t, *schema, "dsp", "alice"));
  REQUIRE(project::save_team(root, t));
  git(root, {"init", "-q"});
  git(root, {"add", "-A"});
  git(root, {"commit", "-q", "-m", "start"});
  const fs::path alice = out.path() / "alice";
  REQUIRE(edit::export_workspace(root, "alice", alice));

  // Alice, in her workspace: bob gets dsp.echo; mix is not hers to give.
  CHECK_FALSE(project::nested_assign_problem(alice, "mix").empty());
  CHECK(project::nested_assign_problem(alice, "dsp.echo").empty());
  auto ws_schema = project::load_schema(alice);
  REQUIRE(ws_schema);
  project::Team sub;
  sub.project = "wavkit";
  sub.organizer = "alice";
  sub.members = {{"bob", "owner"}};
  REQUIRE(project::assign_block(sub, *ws_schema, "dsp.echo", "bob"));
  REQUIRE(project::save_team(alice, sub));
  git(alice, {"add", "-A"}, "alice");
  git(alice, {"commit", "-q", "-m", "bob gets dsp.echo"}, "alice");
  const fs::path bob = out.path() / "bob";
  auto be = edit::export_workspace(alice, "bob", bob);
  REQUIRE_MESSAGE(be, (be ? "" : be.error().str()));
  CHECK(fs::exists(bob / "blocks/dsp/echo/impl"));
  CHECK_FALSE(fs::exists(bob / "blocks/dsp/gain/impl"));  // alice's other blocks are not bob's

  // Bob's work goes to alice ...
  append(bob / "blocks/dsp/echo/impl/echo.cpp", "// from bob\n");
  git(bob, {"commit", "-q", "-a", "-m", "echo: smoother"}, "bob");
  auto bb = edit::submit_workspace(bob, out.path() / "bob.kkbundle");
  REQUIRE(bb);
  {
    test::TempDir scratch{"nested_verify_bob"};
    auto v = edit::verify_bundle(alice, bb->first, scratch.path());
    REQUIRE_MESSAGE(v, (v ? "" : v.error().str()));
    CHECK_MESSAGE(v->ok(), edit::verdict_text(*v));  // the checks count alice's blocks only
    REQUIRE(edit::accept_bundle(alice, *v, scratch.path()));
  }
  git(alice, {"merge", "-q", "--no-edit", "integration"}, "alice");
  // ... and alice's (with bob's inside) to the organizer; her team.ksl stays hers.
  auto ab = edit::submit_workspace(alice, out.path() / "alice.kkbundle");
  REQUIRE(ab);
  test::TempDir scratch{"nested_verify_alice"};
  auto v = edit::verify_bundle(root, ab->first, scratch.path());
  REQUIRE(v);
  CHECK_MESSAGE(v->ok(), edit::verdict_text(*v));
  bool echo = false;
  for (const auto& [op, path] : v->changed) {
    CHECK(path != "team.ksl");
    echo = echo || path == "blocks/dsp/echo/impl/echo.cpp";
  }
  CHECK(echo);
  REQUIRE(edit::accept_bundle(root, *v, scratch.path()));
  CHECK(base::contains(git(root, {"show", "integration:blocks/dsp/echo/impl/echo.cpp"}), "// from bob"));
  const auto org_team = git(root, {"show", "integration:team.ksl"});
  CHECK(base::contains(org_team, "dsp alice"));  // the organizer's own team.ksl, not alice's
  CHECK_FALSE(base::contains(org_team, "bob"));
}
