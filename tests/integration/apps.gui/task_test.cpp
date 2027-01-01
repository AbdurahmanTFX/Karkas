// What the window shows of the work of the user's AI (docs/adr/0123): the blocks it changes, the last check, the way back.
#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/build/done.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/test/own_agents.hpp"
#include "kk/test/support.hpp"
#include "wait_for.hpp"

using namespace kk;
using test::wait_for;

namespace {

constexpr const char* kCode = "def run():\n    return 1\n";

// A small game somebody else's AI works on.
struct Game {
  test::TempDir dir;
  test::Env data{"XDG_DATA_HOME", (dir.path() / "kept").string()};
  std::filesystem::path root = dir.path() / "game";

  explicit Game(const std::string& mode = "tool") {
    test::write(root / "project.ksl", "@project game\nlang    python\n");
    test::write(root / "karkas.toml", "[agents]\nmode = \"" + mode + "\"\n[done]\nstart = false\n[test]\ncommand = \"true\"\n");
    card("app", "kind    entry\ncall    scene:run\n");
    card("scene", "kind    leaf\nfn      run() -> int\ninv     it ends\n");
    test::write(root / "blocks/app/main.py", "import scene\nscene.run()\n");
    test::write(root / "blocks/scene/scene.py", kCode);
  }
  void card(const std::string& id, const std::string& lines) { test::write(root / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose does " + id + "\nthread  main\n" + lines); }
};

}  // namespace

TEST_CASE("window: what the AI of the user changed since it was asked, and whether the last check still counts") {
  Game g;
  REQUIRE(edit::take_snapshot(g.root, "make the scene longer", "chat"));
  const auto print = edit::fingerprint(g.root);
  REQUIRE(print);
  build::Done d;
  d.checked = true;
  d.fingerprint = *print;
  d.at = 1;
  d.missing.push_back({"stub", "scene", "run() gives a number"});
  REQUIRE(build::save_done(g.root, d));
  gui::Worker w(g.root, project::Config{}, [] {});
  w.set_request({});
  auto m = wait_for(w, [](const gui::Model& x) { return x.snap != nullptr && x.settled && !x.work->snapshots.empty(); });
  REQUIRE(m);
  CHECK(m->work->snapshots.front().label == "make the scene longer");
  CHECK(m->work->touched.empty());
  REQUIRE(m->work->done);
  CHECK(m->work->done->missing == d.missing);
  CHECK_FALSE(m->work->done_is_old);

  test::write(g.root / "blocks/scene/scene.py", "def run():\n    return 2\n");
  test::write(g.root / "notes.txt", "mine\n");
  m = wait_for(w, [](const gui::Model& x) { return !x.work->touched.empty(); });
  REQUIRE(m);
  CHECK((m->work->touched == std::vector<std::string>{"scene"}));
  CHECK(m->work->files == 2);
  CHECK(m->work->outside == 1);
  CHECK(m->work->done_is_old);
}

TEST_CASE("window: the project goes back to what it was before a message, and what is lost by it is said first") {
  Game g;
  const auto kept = edit::take_snapshot(g.root, "a boss level", "chat");
  REQUIRE(kept);
  test::write(g.root / "blocks/scene/scene.py", "def run():\n    pass\n");
  test::write(g.root / "blocks/scene/boss.py", "x = 1\n");
  gui::Worker w(g.root, project::Config{}, [] {});
  w.set_request({});
  REQUIRE(wait_for(w, [](const gui::Model& x) { return x.work->touched.size() == 1; }));
  w.look_back(kept->id);
  auto m = wait_for(w, [&](const gui::Model& x) { return x.back.id == kept->id; });
  REQUIRE(m);
  CHECK(m->back.error.empty());
  CHECK_MESSAGE((m->back.lost.added == std::vector<std::string>{"blocks/scene/boss.py"}), base::join(m->back.lost.added, " "));
  CHECK((m->back.lost.edited == std::vector<std::string>{"blocks/scene/scene.py"}));
  w.go_back(kept->id);
  m = wait_for(w, [](const gui::Model& x) { return x.settled && x.work->touched.empty() && x.work->snapshots.size() == 2; });
  REQUIRE(m);
  CHECK(test::read(g.root / "blocks/scene/scene.py") == kCode);
  CHECK_FALSE(std::filesystem::exists(g.root / "blocks/scene/boss.py"));
  CHECK_MESSAGE(base::contains(m->message, kept->id), m->message);
  CHECK(m->back.id.empty());

  w.look_back("S-9999");
  m = wait_for(w, [](const gui::Model& x) { return x.back.id == "S-9999"; });
  REQUIRE(m);
  CHECK_FALSE(m->back.error.empty());
}

TEST_CASE("window: where a block is only looked at nothing goes back") {
  Game g;
  const auto kept = edit::take_snapshot(g.root, "", "chat");
  REQUIRE(kept);
  test::write(g.root / "blocks/scene/scene.py", "x = 1\n");
  gui::Worker w(g.root, project::Config{}, [] {});
  w.only_look();
  w.set_request({});
  REQUIRE(wait_for(w, [](const gui::Model& x) { return x.snap != nullptr; }));
  w.go_back(kept->id);
  REQUIRE(wait_for(w, [](const gui::Model& x) { return !x.message.empty(); }));
  CHECK(test::read(g.root / "blocks/scene/scene.py") == "x = 1\n");
}

TEST_CASE("window: the check runs beside it, its answer comes into the window") {
  Game g;
  gui::Worker w(g.root, project::Config{}, [] {});
  w.set_request({});
  REQUIRE(wait_for(w, [](const gui::Model& x) { return x.snap != nullptr && x.settled; }));
  w.check_done(KK_KARKAS);
  REQUIRE(wait_for(w, [](const gui::Model& x) { return x.checking; }));
  const auto m = wait_for(w, [](const gui::Model& x) { return !x.checking && x.work->done; }, std::chrono::seconds(90));
  REQUIRE(m);
  CHECK(m->check_error.empty());
  CHECK(m->work->done->checked);
  CHECK(m->work->done_is_old == false);

  w.check_done(g.root / "no/such/karkas");
  const auto failed = wait_for(w, [](const gui::Model& x) { return !x.checking && !x.check_error.empty(); });
  CHECK(failed);
}

TEST_CASE("window: a project the agents of Karkas work in has no such list") {
  const test::OwnAgents on;
  Game g("api");
  REQUIRE(edit::take_snapshot(g.root, "a task", "chat"));
  gui::Worker w(g.root, project::Config{}, [] {});
  w.set_request({});
  const auto m = wait_for(w, [](const gui::Model& x) { return x.snap != nullptr && x.settled; });
  REQUIRE(m);
  CHECK(m->work->snapshots.empty());
}
