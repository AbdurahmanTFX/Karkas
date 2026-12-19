// The tests of a project outside C/C++ run as one command: what failed is told to the block it belongs to (docs/adr/0092).
#include <doctest/doctest.h>

#include "kk/base/text.hpp"
#include "kk/build/repair.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"
#include "kk/test/project_setup.hpp"

using namespace kk;
using namespace kk::test;

TEST_CASE("own tests: a failing test of another block is no failure of the block asked about (ADR 0092)") {
  Site g;
  write(g.d / "blocks/app/tests/unit/app.test.js", "");
  write(g.d / "blocks/gallery/tests/unit/gallery.test.js", "");
#ifdef _WIN32
  g.cfg.test_command = "echo test at blocks/app/tests/unit/app.test.js:1:1& echo x the whole page& exit 1";
#else
  g.cfg.test_command = "echo 'test at blocks/app/tests/unit/app.test.js:1:1'; echo 'x the whole page'; exit 1";
#endif
  build::TestService svc(g.d.path(), g.cfg);
  auto gallery = svc.build_and_test({"gallery"});
  REQUIRE(gallery);
  CHECK(gallery->ok);
  CHECK_MESSAGE(base::contains(gallery->text, "the tests of gallery pass, others fail\nfailed, of other blocks: app (unit: app.test.js: the whole page)"), gallery->text);
  auto app = svc.build_and_test({"app"});
  REQUIRE(app);
  CHECK_FALSE(app->ok);
  CHECK_FALSE(build::block_ok(*app, "app"));
  CHECK(build::block_ok(*app, "gallery"));
  auto all = svc.check_project();
  REQUIRE(all);
  CHECK_FALSE(all->ok);
  // What failed before a ticket is told apart by its name.
  auto s = project::load_schema(g.d.path());
  REQUIRE(s);
  CHECK(build::regressions(*s, build::baseline_of(*all), *all).empty());
  build::TestRun good;
  good.build_ok = good.ok = true;
  const auto news = build::regressions(*s, build::baseline_of(good), *all);
  REQUIRE(news.size() == 1);
  CHECK(news[0].block == "app");
}
