#include <doctest/doctest.h>

#include <nlohmann/json.hpp>
#include <string>

#include "kk/base/text.hpp"
#include "kk/build/repair.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"
#include "kk/test/project_setup.hpp"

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
    CHECK_MESSAGE(base::contains(first, w), w << "\n" << first);
  }
  CHECK_MESSAGE(base::contains(g.sent(5), "no test runs the program as a whole"), g.sent(5));
  CHECK_MESSAGE(base::contains(*r, "builder: done"), *r);
  CHECK(base::contains(g.file("blocks/gallery/gallery.js"), "texts.title"));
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
  CHECK_MESSAGE(base::contains(g.sent(2), "earlier sessions of this work"), g.sent(2));
  CHECK_MESSAGE(base::contains(g.sent(2), "Write these blocks, every function and guarantee of their cards: app, theme"), g.sent(2));
  CHECK_MESSAGE(base::contains(g.sent(3), "@view app "), g.sent(3));
  CHECK_MESSAGE(base::contains(*r, "builder: unfinished"), *r);
}

TEST_CASE("one session: a ticket of a small project has no orchestrator, the result names the blocks it changed (ADR 0092)") {
  Small g;
  g.writes("blocks/gallery/gallery.js", "var gallery = { render: function (root) { return root.pigs; } };\n");
  g.writes("blocks/app/app.js", "gallery.render(document.body);  // pigs\n");
  g.done("more pigs");
  auto r = g.start().task("more pigs");
  REQUIRE(r);
  CHECK(g.model.calls.size() == 3);
  CHECK_MESSAGE(base::contains(g.sent(0), "=== blocks/gallery/gallery.js\nvar gallery"), g.sent(0));
  CHECK_MESSAGE(base::contains(*r, "status  closed"), *r);
  CHECK_MESSAGE(base::contains(*r, "one agent did it: app, gallery"), *r);
  CHECK(base::contains(g.file("blocks/gallery/block.ksl"), "T-0001"));  // the history of the card
}

TEST_CASE("one session: a change of the cards waits for the human, with Auto the agent goes on (ADR 0092)") {
  const json ask = {{"status", "needs_contract_change"}, {"cause", "a menu"}, {"proposal", "~ @block gallery\n+ fn menu(root) -> void\n"}};
  Small g;
  g.model.tool("report", ask);
  auto r = g.start().task("a menu");
  REQUIRE(r);
  CHECK_MESSAGE(base::contains(*r, "C-0001 needs human approval"), *r);

  Small a;
  a.cfg.auto_approve = true;
  a.model.tool("report", ask);
  a.writes("blocks/gallery/gallery.js", "var gallery = { render: function (root) {}, menu: function (root) {} };\n");
  a.done();
  auto s = a.start().task("a menu");
  REQUIRE(s);
  CHECK_MESSAGE(base::contains(*s, "status  closed"), *s);
  CHECK(base::contains(a.file("blocks/gallery/block.ksl"), "menu(root)"));
}

TEST_CASE("one session: what it cannot do goes to the orchestrator with what it said (ADR 0092)") {
  Small g;
  g.model.tool("report", {{"status", "failed"}, {"cause", "no such picture"}, {"fix", ""}});
  g.model.tool("escalate", {{"note", "enough"}});
  auto r = g.start().task("a picture");
  REQUIRE(r);
  CHECK(g.model.calls.size() == 2);
  CHECK_MESSAGE(base::contains(g.sent(1), "no such picture"), g.sent(1));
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
  CHECK_MESSAGE(base::contains(g.sent(1), "- gallery: its part\n- app: then app\n"), g.sent(1));
  CHECK_MESSAGE(base::contains(g.sent(3), "you may write the files in the folders of gallery, app"), g.sent(3));
  CHECK_MESSAGE(base::contains(*r, "one agent did it: app, gallery"), *r);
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
  CHECK_FALSE(base::contains(first(off), "You are the BUILDER"));
  Small one;
  CHECK_FALSE(base::contains(first(one, "gallery"), "You are the BUILDER"));
  Small own;
  own.cfg.block_tiers["gallery"] = "strong";
  CHECK_FALSE(base::contains(first(own), "You are the BUILDER"));
  Small same;
  for (const char* b : {"app", "gallery", "theme"}) same.cfg.block_tiers[b] = "strong";  // the same for all: it is the builder's
  CHECK(base::contains(first(same), "You are the BUILDER"));
  CHECK(same.model.calls[0].tier == "strong");
  Small on;
  CHECK(base::contains(first(on), "You are the BUILDER"));
}

TEST_CASE("whole test: files of the blocks by name, an import, or the page (ADR 0092)") {
  Small g;
  g.card("app", "kind entry\nthread ui\ncall gallery:render\ncall content:texts\nuse theme\n");
  g.card("content", "kind leaf\nthread any\nfn texts() -> list\n");
  write(g.d / "blocks/content/content.js", "var content = {};\n");
  auto why = [&] {
    auto s = project::load_schema(g.d.path());
    REQUIRE(s);
    return build::no_whole_test(*s);
  };
  CHECK_MESSAGE(base::contains(why(), "blocks/app/tests/unit/ that loads the real files of content, gallery"), why());
  write(g.d / "blocks/app/tests/unit/app.test.js", "const gallery = { render() {} };  // a stand-in\n");
  CHECK_FALSE(why().empty());
  write(g.d / "blocks/gallery/tests/unit/gallery.test.js", "require('../../gallery.js');\nrequire('../../../content/content.js');\n");
  CHECK_FALSE(why().empty());  // real data, but nothing is started
  write(g.d / "blocks/app/tests/unit/app.test.js", "require('../../../gallery/gallery.js');\nrequire('../../../content/content.js');\n");
  CHECK(why().empty());
  write(g.d / "blocks/app/tests/unit/app.test.js", "const page = read('../../index.html');\n");
  CHECK(why().empty());
}
