// A small project outside C/C++ is written and changed by one agent over all of its blocks (docs/adr/0092).
#include <algorithm>

#include "kk/agents/repair.hpp"
#include "project_setup.hpp"

using namespace kk;
using namespace kk::test;

namespace {

struct Small : Site {
  explicit Small(bool written = true) : Site(written) {
    g_config();
    if (written) return;
    card("app", "kind entry\nthread ui\ncall gallery:render\ncall content:texts\nuse theme\n");
    card("content", "kind leaf\nthread any\nfn texts() -> list\n");
    card("gallery", "kind leaf\nthread ui\nfn render(root, texts) -> void\nnote texts: { title }\n");
  }
  void g_config() {
    cfg.one_session_blocks = 12;
    cfg.test_command = "node --test";
  }
  void writes(const std::string& path, const std::string& text) { model.tool("write_file", {{"path", path}, {"content", text}}); }
  void done(const std::string& what = "did it") { model.tool("report", report("done", what)); }
  void whole_page() {
    writes("blocks/content/content.js", "var content = { texts: function () { return { title: 'a' }; } };\n");
    writes("blocks/gallery/gallery.js", "var gallery = { render: function (root, texts) { root.x = texts.title; } };\n");
    writes("blocks/app/app.js", "gallery.render(document.body, content.texts());\n");
    writes("blocks/theme/theme.css", "body { margin: 0 }\n");
  }
  std::string file(const std::string& path) { return read(d / path); }
};

}  // namespace

TEST_CASE("one session: implement gives a small project to one agent, which is asked once for a test of the whole (ADR 0092)") {
  Small g(false);
  g.whole_page();
  g.done();  // refused: no test runs the blocks together
  g.writes("blocks/app/tests/unit/whole.test.js", "require('../../../content/content.js'); require('../../../gallery/gallery.js');\n");
  g.done();
  auto r = g.start().implement("all");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.model.calls.size() == 7);  // one run for four blocks
  const auto first = g.sent(0);
  for (const char* w : {"You are the BUILDER", "@block gallery", "@block app", "Write these blocks", "content, gallery, app, theme", "node --test"}) {
    CHECK_MESSAGE(core::contains(first, w), w << "\n" << first);
  }
  CHECK_MESSAGE(core::contains(g.sent(5), "no test runs the program as a whole"), g.sent(5));
  CHECK_MESSAGE(core::contains(*r, "builder: done"), *r);
  CHECK(core::contains(g.file("blocks/gallery/gallery.js"), "texts.title"));
}

TEST_CASE("one session: what the one agent leaves unwritten goes to an agent per block (ADR 0092)") {
  Small g(false);
  g.cfg.max_steps_repair = 2;
  g.writes("blocks/content/content.js", "var content = { texts: function () { return { title: 'a' }; } };\n");
  g.writes("blocks/gallery/gallery.js", "var gallery = { render: function (root, texts) { root.x = texts.title; } };\n");
  g.model.tool("report", report("failed"));  // the second session gives up
  g.writes("app.js", "gallery.render(document.body, content.texts());\n");
  g.done();
  g.done();  // the composer too is asked once for a test of the whole
  g.writes("theme.css", "body { margin: 0 }\n");
  g.done();
  auto r = g.start().implement("all");
  REQUIRE(r);
  CHECK_MESSAGE(core::contains(g.sent(2), "earlier sessions of this work"), g.sent(2));
  CHECK_MESSAGE(core::contains(g.sent(2), "Write these blocks, every function and guarantee of their cards: app, theme"), g.sent(2));
  CHECK_MESSAGE(core::contains(g.sent(3), "@view app "), g.sent(3));
  CHECK_MESSAGE(core::contains(*r, "builder: unfinished"), *r);
}

TEST_CASE("one session: a ticket of a small project has no orchestrator, the result names the blocks it changed (ADR 0092)") {
  Small g;
  g.writes("blocks/gallery/gallery.js", "var gallery = { render: function (root) { return root.pigs; } };\n");
  g.writes("blocks/app/app.js", "gallery.render(document.body);  // pigs\n");
  g.done("more pigs");
  auto r = g.start().task("more pigs");
  REQUIRE(r);
  CHECK(g.model.calls.size() == 3);
  CHECK_MESSAGE(core::contains(g.sent(0), "=== blocks/gallery/gallery.js\nvar gallery"), g.sent(0));
  CHECK_MESSAGE(core::contains(*r, "status  closed"), *r);
  CHECK_MESSAGE(core::contains(*r, "one agent did it: app, gallery"), *r);
  CHECK(core::contains(g.file("blocks/gallery/block.ksl"), "T-0001"));  // the history of the card
}

TEST_CASE("one session: a change of the cards waits for the human, with Auto the agent goes on (ADR 0092)") {
  const json ask = {{"status", "needs_contract_change"}, {"cause", "a menu"}, {"proposal", "~ @block gallery\n+ fn menu(root) -> void\n"}};
  Small g;
  g.model.tool("report", ask);
  auto r = g.start().task("a menu");
  REQUIRE(r);
  CHECK_MESSAGE(core::contains(*r, "C-0001 needs human approval"), *r);

  Small a;
  a.cfg.auto_approve = true;
  a.model.tool("report", ask);
  a.writes("blocks/gallery/gallery.js", "var gallery = { render: function (root) {}, menu: function (root) {} };\n");
  a.done();
  auto s = a.start().task("a menu");
  REQUIRE(s);
  CHECK_MESSAGE(core::contains(*s, "status  closed"), *s);
  CHECK(core::contains(a.file("blocks/gallery/block.ksl"), "menu(root)"));
}

TEST_CASE("one session: what it cannot do goes to the orchestrator with what it said (ADR 0092)") {
  Small g;
  g.model.tool("report", {{"status", "failed"}, {"cause", "no such picture"}, {"fix", ""}});
  g.model.tool("escalate", {{"note", "enough"}});
  auto r = g.start().task("a picture");
  REQUIRE(r);
  CHECK(g.model.calls.size() == 2);
  CHECK_MESSAGE(core::contains(g.sent(1), "no such picture"), g.sent(1));
}

TEST_CASE("one session: a larger project keeps an agent per block, a plan of few blocks goes to one (ADR 0092)") {
  Small g;
  g.cfg.one_session_blocks = 2;  // the site has three
  g.model.tool("dispatch", dispatch("gallery", {"app"}));
  g.writes("blocks/gallery/gallery.js", "var gallery = { render: function (root) { return 2; } };\n");
  g.writes("blocks/theme/theme.css", "b {}\n");  // not in the plan
  g.writes("blocks/app/app.js", "gallery.render(document.body);  // 2\n");
  g.done();
  auto r = g.start().task("two pigs");
  REQUIRE(r);
  CHECK(g.model.calls.size() == 5);
  CHECK_MESSAGE(core::contains(g.sent(1), "- gallery: its part\n- app: then app\n"), g.sent(1));
  CHECK_MESSAGE(core::contains(g.sent(3), "you may write the files in the folders of gallery, app"), g.sent(3));
  CHECK_MESSAGE(core::contains(*r, "one agent did it: app, gallery"), *r);
}

TEST_CASE("one session: never for C++, with the switch off, with one block named, or with a model of its own (ADR 0092)") {
  auto first = [](Small& g, const std::string& scope = "") {
    g.model.tool("escalate", {{"note", "enough"}});
    g.model.tool("report", report("needs_info"));
    (void)g.start().task("more pigs", scope);
    return g.sent(0);
  };
  Small off;
  off.cfg.one_session_blocks = 0;
  CHECK_FALSE(core::contains(first(off), "You are the BUILDER"));
  Small one;
  CHECK_FALSE(core::contains(first(one, "gallery"), "You are the BUILDER"));
  Small own;
  own.cfg.block_tiers["gallery"] = "strong";
  CHECK_FALSE(core::contains(first(own), "You are the BUILDER"));
  Small same;
  for (const char* b : {"app", "gallery", "theme"}) same.cfg.block_tiers[b] = "strong";  // the same for all: it is the builder's
  CHECK(core::contains(first(same), "You are the BUILDER"));
  CHECK(same.model.calls[0].tier == "strong");
  Small on;
  CHECK(core::contains(first(on), "You are the BUILDER"));
}

TEST_CASE("whole test: files of the blocks by name, an import, or the page (ADR 0092)") {
  Small g;
  g.card("app", "kind entry\nthread ui\ncall gallery:render\ncall content:texts\nuse theme\n");
  g.card("content", "kind leaf\nthread any\nfn texts() -> list\n");
  write(g.d / "blocks/content/content.js", "var content = {};\n");
  auto why = [&] {
    auto s = core::load_schema(g.d.path());
    REQUIRE(s);
    return agents::no_whole_test(*s);
  };
  CHECK_MESSAGE(core::contains(why(), "blocks/app/tests/unit/ that loads the real files of content, gallery"), why());
  write(g.d / "blocks/app/tests/unit/app.test.js", "const gallery = { render() {} };  // a stand-in\n");
  CHECK_FALSE(why().empty());
  write(g.d / "blocks/gallery/tests/unit/gallery.test.js", "require('../../gallery.js');\nrequire('../../../content/content.js');\n");
  CHECK_FALSE(why().empty());  // real data, but nothing is started
  write(g.d / "blocks/app/tests/unit/app.test.js", "require('../../../gallery/gallery.js');\nrequire('../../../content/content.js');\n");
  CHECK(why().empty());
  write(g.d / "blocks/app/tests/unit/app.test.js", "const page = read('../../index.html');\n");
  CHECK(why().empty());
}

// --- tests that fail elsewhere ---------------------------------------------------------------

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
