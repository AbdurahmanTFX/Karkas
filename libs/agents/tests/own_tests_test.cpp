// A small project outside C/C++ is written and changed by one agent over all of its blocks (docs/adr/0092).
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "kk/agents/repair.hpp"
#include "project_setup.hpp"

using namespace kk;
using namespace kk::test;

TEST_CASE("own tests: whose tests failed is read from the files a runner names (ADR 0092)") {
  std::vector<index::CodeFile> files(3);
  files[0].path = "blocks/app/tests/unit/app.test.js", files[1].path = "blocks/hud/tests/unit/hud.test.js", files[2].path = "blocks/hud/tests/unit/test_hud.py";
  files[0].block = "app", files[1].block = files[2].block = "hud";
  for (auto& f : files) f.role = "test";
  auto failed = [&](const std::string& output) {
    std::vector<std::string> out;
    for (const auto& t : agents::failed_tests_by_block(output, files)) out.push_back(t.block + " " + core::join(t.failures, " | "));
    return out;
  };
  CHECK(failed("\xe2\x9c\x94 shows (1.2ms)\n\xe2\x9c\x96 failing tests:\n\ntest at blocks/app/tests/unit/app.test.js:160:1\n\xe2\x9c\x96 full game flow (89.1ms)\n"
               "    at TestContext.<anonymous> (/home/x/blocks/app/tests/unit/app.test.js:170:3)\n") == std::vector<std::string>{"app unit: app.test.js: full game flow"});
  CHECK(failed("blocks/hud/tests/unit/test_hud.py ..F   [100%]\nE  assert 1 == 2\nFAILED blocks/hud/tests/unit/test_hud.py::test_mount - assert 1 == 2\n") ==
        std::vector<std::string>{"hud unit: test_hud.py: test_mount"});
  CHECK(failed("PASS blocks/app/tests/unit/app.test.js\nFAIL blocks/hud/tests/unit/hud.test.js\n") == std::vector<std::string>{"hud unit: hud.test.js"});
  CHECK(failed("2 of 5 failed\n").empty());
}

TEST_CASE("own tests: a failing test of another block is no failure of the block asked about (ADR 0092)") {
  Site g;
  write(g.d / "blocks/app/tests/unit/app.test.js", "");
  write(g.d / "blocks/gallery/tests/unit/gallery.test.js", "");
#ifdef _WIN32
  g.cfg.test_command = "echo test at blocks/app/tests/unit/app.test.js:1:1& echo x the whole page& exit 1";
#else
  g.cfg.test_command = "echo 'test at blocks/app/tests/unit/app.test.js:1:1'; echo 'x the whole page'; exit 1";
#endif
  agents::TestService svc(g.d.path(), g.cfg);
  auto gallery = svc.build_and_test({"gallery"});
  REQUIRE(gallery);
  CHECK(gallery->ok);
  CHECK_MESSAGE(core::contains(gallery->text, "the tests of gallery pass, others fail\nfailed, of other blocks: app (unit: app.test.js: the whole page)"), gallery->text);
  auto app = svc.build_and_test({"app"});
  REQUIRE(app);
  CHECK_FALSE(app->ok);
  CHECK_FALSE(agents::block_ok(*app, "app"));
  CHECK(agents::block_ok(*app, "gallery"));
  auto all = svc.check_project();
  REQUIRE(all);
  CHECK_FALSE(all->ok);
  // What failed before a ticket is told apart by its name.
  auto s = core::load_schema(g.d.path());
  REQUIRE(s);
  CHECK(agents::regressions(*s, agents::baseline_of(*all), *all).empty());
  agents::TestRun good;
  good.build_ok = good.ok = true;
  const auto news = agents::regressions(*s, agents::baseline_of(good), *all);
  REQUIRE(news.size() == 1);
  CHECK(news[0].block == "app");
}
