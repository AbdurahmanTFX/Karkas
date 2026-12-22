#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/leaf_tools.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/legacy.hpp"
#include "kk/test/support.hpp"
#include "kk/test/scripted.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

TEST_CASE("imported sandbox: a worker reads its files, the headers of linked blocks and unowned data") {
  Legacy p;
  test::write(p / "data/levels.txt", "level 1\n");
  test::write(p / ".env", "SECRET=1\n");
  agents::Sandbox sb(p.schema(), "game.player", agents::Role::Worker);
  CHECK(sb.imported());
  CHECK(sb.own_files() == std::vector<std::string>{"src/game/player.cpp", "src/game/hpp/player.hpp"});
  CHECK(sb.resolve_read("src/game/player.cpp"));
  CHECK(sb.resolve_read("src/game/hpp/player.hpp"));
  CHECK(sb.resolve_read("src/game/hpp/world.hpp"));      // call game.world
  CHECK(sb.resolve_read("src/game/hpp/inventory.hpp"));  // shared
  CHECK(sb.resolve_read("src/util/math.h"));             // use util.math
  CHECK(sb.resolve_read("blocks/game/player/block.ksl"));
  CHECK(sb.resolve_read("data/levels.txt"));  // a file of no block that is not code
  CHECK(sb.resolve_read("."));
  CHECK(sb.display(*sb.resolve_read("src/game/hpp/world.hpp")) == "src/game/hpp/world.hpp");
  auto neighbors = sb.neighbor_blocks();
  for (const char* n : {"game.world", "game.inventory", "util.math"}) {
    CHECK(std::find(neighbors.begin(), neighbors.end(), n) != neighbors.end());
  }
  auto src = sb.resolve_read("src/game/world.cpp");  // a linked block's source
  REQUIRE_FALSE(src);
  CHECK(base::contains(src.error().message, "belongs to block game.world"));
  auto cam = sb.resolve_read("src/util/hpp/camera.hpp");
  REQUIRE_FALSE(cam);
  CHECK(base::contains(cam.error().message, "belongs to block util.camera, which is not linked to game.player"));
  CHECK_FALSE(sb.resolve_read("third_party/tiny/tiny.cpp"));  // code of no block
  CHECK_FALSE(sb.resolve_read("blocks/game/world/block.ksl"));
  CHECK_FALSE(sb.resolve_read(".env"));
  CHECK_FALSE(sb.resolve_read("../legacy/src/game/player.cpp"));
  CHECK_FALSE(sb.resolve_read("/etc/passwd"));
}

TEST_CASE("sandbox: who tests a guarantee does not see the code of the block, only what it shows (ADR 0095)") {
  Legacy p;
  agents::Sandbox open(p.schema(), "game.player", agents::Role::Tester);
  CHECK(open.resolve_read("src/game/player.cpp"));  // the tester of a feature reads what was changed
  auto sb = open;
  sb.hide_code();
  CHECK(sb.own_files() == std::vector<std::string>{"src/game/hpp/player.hpp"});
  CHECK(sb.resolve_read("src/game/hpp/player.hpp"));
  const auto code = sb.resolve_read("src/game/player.cpp");
  REQUIRE_FALSE(code);
  CHECK(base::contains(code.error().message, "written from the guarantee"));
  for (const auto& f : sb.search_files(p.path())) CHECK(f.filename() != "player.cpp");

  // A block whose files lie in its folder has no api/: they are hidden, its tests are not.
  test::TempDir d("flat");
  test::write(d / "project.ksl", "@project notes\nlang python\n");
  test::write(d / "blocks/store/block.ksl", "@block store\npurpose keeps notes\nkind    leaf\nthread  any\nfn      put(note) -> int\n");
  test::write(d / "blocks/store/store.py", "def put(note):\n    return 1\n");
  test::write(d / "blocks/store/deep/more.py", "x = 1\n");
  test::write(d / "blocks/store/tests/contract/test_store.py", "def test_put():\n    assert True\n");
  const auto schema = project::load_schema(d.path());
  REQUIRE(schema);
  agents::Sandbox flat(*schema, "store", agents::Role::Tester);
  CHECK(flat.resolve_read("store.py"));
  flat.hide_code();
  CHECK_FALSE(flat.resolve_read("store.py"));
  CHECK_FALSE(flat.resolve_read("deep/more.py"));
  CHECK(flat.resolve_read("tests/contract/test_store.py"));
  CHECK(flat.resolve_write("tests/contract/test_more.py"));
}

TEST_CASE("imported sandbox: only the files of the card are written, headers by the access of the run") {
  Legacy p;
  test::write(p / "data/levels.txt", "level 1\n");
  agents::Sandbox sb(p.schema(), "game.player", agents::Role::Worker);
  CHECK(sb.resolve_write("src/game/player.cpp"));
  auto header = sb.resolve_write("src/game/hpp/player.hpp");  // no access given: read-only
  REQUIRE_FALSE(header);
  CHECK(base::contains(header.error().message, "read-only"));
  sb.set_api_access(agents::ApiAccess::Imported);
  REQUIRE(sb.resolve_write("src/game/hpp/player.hpp"));
  CHECK(sb.is_own_api(*sb.resolve_write("src/game/hpp/player.hpp")));
  CHECK_FALSE(sb.is_own_api(*sb.resolve_write("src/game/player.cpp")));
  auto other = sb.resolve_write("src/game/world.cpp");
  REQUIRE_FALSE(other);
  CHECK(base::contains(other.error().message, "src/game/world.cpp belongs to block game.world"));
  auto data = sb.resolve_write("data/levels.txt");
  REQUIRE_FALSE(data);
  CHECK(base::contains(data.error().message, "'~ @block game.player' and '+ files data/levels.txt'"));
  // The tester of an imported block is the behaviour tester (ADR 0029): its prompt says to read the code
  // the workers changed, so it reads every file of its card (a block of one .cpp has no header to read,
  // bugs.txt 24), and writes none of them.
  agents::Sandbox tester(p.schema(), "game.player", agents::Role::Tester);
  CHECK(tester.resolve_read("src/game/hpp/player.hpp"));
  CHECK(tester.resolve_read("src/game/player.cpp"));
  CHECK(tester.own_files() == std::vector<std::string>{"src/game/player.cpp", "src/game/hpp/player.hpp"});
  CHECK_FALSE(tester.resolve_write("src/game/hpp/player.hpp"));
  CHECK_FALSE(tester.resolve_write("src/game/player.cpp"));
  auto world = tester.resolve_read("src/game/world.cpp");  // another block's code stays closed
  REQUIRE_FALSE(world);
  CHECK(base::contains(world.error().message, "belongs to block game.world"));
}

TEST_CASE("imported tools: a header keeps its public part, list_dir and grep show what is readable") {
  Legacy p;
  test::FakeTests tests;
  agents::Sandbox sb(p.schema(), "game.player", agents::Role::Worker);
  sb.set_api_access(agents::ApiAccess::Imported);
  agents::LeafToolHost host(std::move(sb), agents::Role::Worker, tests, {"game.player"});
  auto edit = [&](const std::string& id, const std::string& path, const std::string& old, const std::string& now) {
    return host.call({id, "edit_file", json{{"path", path}, {"old", old}, {"new", now}}.dump()});
  };
  auto priv = edit("1", "src/game/hpp/player.hpp", "    Inventory bag_;\n", "    Inventory bag_;\n    float speed_ = 1.0f;\n");
  CHECK_MESSAGE(!priv.is_error, priv.content);
  auto pub = edit("2", "src/game/hpp/player.hpp", "public:\n", "public:\n    void Reset();\n");
  CHECK(pub.is_error);
  CHECK(base::contains(pub.content, "`void Reset()` (in Player) is a new public declaration"));
  CHECK(base::contains(pub.content, "needs_contract_change"));
  CHECK_FALSE(base::contains(test::read(p / "src/game/hpp/player.hpp"), "Reset"));
  CHECK(base::contains(test::read(p / "src/game/hpp/player.hpp"), "speed_"));
  auto src = edit("3", "src/game/player.cpp", "pos_.x + dt", "pos_.x + dt * speed_");
  CHECK_MESSAGE(!src.is_error, src.content);
  CHECK(host.api_written());
  auto ls = host.call({"4", "list_dir", R"({"path":"src/game"})"});
  CHECK(base::contains(ls.content, "player.cpp"));
  CHECK(base::contains(ls.content, "hpp/"));
  CHECK_FALSE(base::contains(ls.content, "world.cpp"));
  CHECK_FALSE(base::contains(ls.content, "main.cpp"));
  CHECK(base::contains(ls.content, "more entries belong to other blocks"));
  auto g = host.call({"5", "grep", R"({"pattern":"IsWalkable"})"});
  CHECK(base::contains(g.content, "src/game/hpp/world.hpp:"));
  CHECK(base::contains(g.content, "src/game/player.cpp:"));
  CHECK_FALSE(base::contains(g.content, "src/game/world.cpp"));
}

TEST_CASE("imported tools: warnings of the own files are shown, a broken own build names the project's CMakeLists") {
  Legacy p;
  test::FakeTests tests;
  tests.fn = [](const std::vector<std::string>&) {
    build::TestRun r{true, true, "", {}, "build ok; tests (true): ok\n"};
    r.build_warnings = "src/game/player.cpp:6:10: warning: unused variable 'v' [-Wunused-variable]\n"
                       "src/game/world.cpp:3:1: warning: something else\n";
    return r;
  };
  agents::LeafToolHost host(agents::Sandbox(p.schema(), "game.player", agents::Role::Worker), agents::Role::Worker, tests, {"game.player"});
  auto t = host.call({"1", "test", "{}"});
  CHECK(base::contains(t.content, "warnings in your files"));
  CHECK(base::contains(t.content, "src/game/player.cpp:6:10: warning: unused variable"));
  CHECK_FALSE(base::contains(t.content, "src/game/world.cpp:3:1"));
  std::string summary = "CMake Error at CMakeLists.txt:4 (add_executable): Cannot find source file: src/game/speed.cpp\n";
  tests.fn = [&](const std::vector<std::string>&) { return build::TestRun{false, false, summary, {}, "build failed\n" + summary}; };
  auto b = host.call({"2", "test", "{}"});
  CHECK(base::contains(b.content, "CMakeLists.txt is the project's own build"));
}

TEST_CASE("imported tools: a data file comes with a card change, and the sandbox follows the approved card") {
  Legacy p;
  test::write(p / "data/levels.txt", "level 1\n");
  test::FakeTests tests;
  agents::LeafToolHost host(agents::Sandbox(p.schema(), "game.player", agents::Role::Worker), agents::Role::Worker, tests, {"game.player"});
  auto refused = host.call({"1", "write_file", json{{"path", "data/levels.txt"}, {"content", "level 1\nlevel 2\n"}}.dump()});
  CHECK(refused.is_error);
  std::string diff;
  host.set_approve_now([&](const std::string&, const std::string& d) -> kk::Result<std::string> {
    diff = d;
    auto card = p / "blocks/game/player/block.ksl";
    test::write(card, test::read(card) + "files data/levels.txt\n");  // what the approval writes
    return std::string("C-0001 approved: 1 card(s) written");
  });
  auto rep = host.call({"2", "report", json{{"status", "needs_contract_change"}, {"cause", "levels are data"},
                                            {"proposal", "~ @block game.player\n+ files data/levels.txt"}}
                                               .dump()});
  CHECK_MESSAGE(!rep.is_error, rep.content);
  CHECK_FALSE(rep.terminal);  // the worker goes on in the same run
  CHECK(base::contains(diff, "+ files data/levels.txt"));
  auto now = host.call({"3", "write_file", json{{"path", "data/levels.txt"}, {"content", "level 1\nlevel 2\n"}}.dump()});
  CHECK_MESSAGE(!now.is_error, now.content);
  CHECK(test::read(p / "data/levels.txt") == "level 1\nlevel 2\n");
  // The card with a data file is a valid card: no E09, the file is no code of the index.
  auto issues = project::check_schema(p.schema());
  for (const auto& i : issues) CHECK_MESSAGE(i.code != "E09", i.str());
}

TEST_CASE("imported blocks: the entry block adds a public name without a card change (bugs.txt 28)") {
  // T-0007 of ~/.config/hypr: the worker of the entry (hyprland.lua) could not add a global function — the
  // file refused it as a new public name, and the card change '+ fn' was refused by E08.
  Legacy p;
  p.card("game.main", "purpose entry point\nkind entry\nthread main\nfiles src/game/main.cpp src/game/setup.lua\n"
                    "call game.world:update\ncall game.world:draw\ncall game.player:update\n"
                    "call game.player:position\ncall game.player:bag\ncall util.camera:follow\n");
  test::write(p / "src/game/setup.lua", "function setup()\n  return 1\nend\n");
  test::write(p / "src/game/world.lua", "function tiles()\n  return 2\nend\n");
  p.card("game.world", "purpose the island\nkind leaf\nthread main\nfiles src/game/world.cpp src/game/hpp/world.hpp src/game/world.lua\n"
                     "fn update(float) -> void\nfn is_walkable(Vec2) -> bool\nfn draw() -> void\ncall util.math:clampf\n");
  test::FakeTests tests;
  auto add_fn = [&](const std::string& block, const std::string& path, const std::string& end) {
    agents::Sandbox sb(p.schema(), block, agents::Role::Worker);
    sb.set_api_access(agents::ApiAccess::Imported);
    agents::LeafToolHost host(std::move(sb), agents::Role::Worker, tests, {block});
    return host.call({"1", "edit_file", json{{"path", path}, {"old", end}, {"new", end + "\nfunction ws_anim(style)\n  return style\nend\n"}}.dump()});
  };
  auto entry = add_fn("game.main", "src/game/setup.lua", "  return 1\nend\n");
  CHECK_MESSAGE(!entry.is_error, entry.content);
  CHECK(base::contains(test::read(p / "src/game/setup.lua"), "function ws_anim(style)"));
  // A leaf keeps its contract: other blocks build on its public names.
  auto leaf = add_fn("game.world", "src/game/world.lua", "  return 2\nend\n");
  CHECK(leaf.is_error);
  CHECK(base::contains(leaf.content, "new public"));
  CHECK_FALSE(base::contains(test::read(p / "src/game/world.lua"), "ws_anim"));
}

TEST_CASE("pinned tools: a worker runs only the commands pinned for its block, without secrets (ADR 0068)") {
  Legacy p;
#ifdef _WIN32
  const std::string tool = "tools/tone.cmd";
  test::write(p / tool, "@if not defined ANTHROPIC_API_KEY set ANTHROPIC_API_KEY=none\r\n@echo tone %~1 key=%ANTHROPIC_API_KEY%\r\n");
#else
  const std::string tool = "tools/tone.sh";
  test::write(p / tool, "#!/bin/sh\necho \"tone $1 key=${ANTHROPIC_API_KEY:-none}\"\n");
  std::filesystem::permissions(p / tool, std::filesystem::perms::owner_all);
#endif
  test::FakeTests tests;
  agents::LeafToolHost plain(agents::Sandbox(p.schema(), "game.player", agents::Role::Worker), agents::Role::Worker, tests, {"game.player"});
  bool listed = false;
  for (const auto& t : plain.tools()) listed = listed || t.name == "run_tool";
  CHECK_FALSE(listed);  // nothing pinned: no run_tool
  agents::LeafToolHost host(agents::Sandbox(p.schema(), "game.player", agents::Role::Worker), agents::Role::Worker, tests, {"game.player"});
  host.set_pinned_tools(p.path(), {tool});
  bool offered = false;
  for (const auto& t : host.tools()) offered = offered || (t.name == "run_tool" && base::contains(t.description, tool));
  CHECK(offered);
  ::setenv("ANTHROPIC_API_KEY", "sk-ant-secret", 1);
  auto r = host.call({"1", "run_tool", json{{"tool", tool}, {"args", {"A4"}}}.dump()});
  ::unsetenv("ANTHROPIC_API_KEY");
  CHECK_MESSAGE(!r.is_error, r.content);
  CHECK(base::contains(r.content, "tone A4 key=none"));  // the key did not reach it
  auto other = host.call({"2", "run_tool", json{{"tool", "/bin/sh"}}.dump()});
  CHECK(other.is_error);
}
