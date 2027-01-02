// Outside C/C++ the files of a block lie in its folder and are their own interface (docs/adr/0086): what its agents are
// told and given, and the way from the cards to a whole page without a frozen api/.
#include <algorithm>

#include "kk/agents/brief.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/build/run.hpp"
#include "kk/edit/edit.hpp"
#include "kk/edit/gen.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/indexed.hpp"
#include "kk/test/support.hpp"
#include "kk/test/project_setup.hpp"

using namespace kk;
using namespace kk::test;

namespace {

// The design of a page, nothing written yet: gallery shows the pictures of content.
struct Design : Site {
  Design() : Site(false) {
    card("app", "kind entry\nthread ui\ncall gallery:render\ncall content:texts\nuse theme\n");
    card("content", "kind leaf\nthread any\nfn texts() -> list\n");
    card("gallery", "kind leaf\nthread ui\ncall content:texts\nfn render(root) -> void\n");
  }
  // The scripted agent of one block: it writes a file and reports.
  void writes(const std::string& path, const std::string& text) {
    model.tool("write_file", {{"path", path}, {"content", text}});
    model.tool("report", report("done", "wrote " + path));
  }
  void whole_page() {
    writes("content.js", "var content = { texts: function () { return ['a']; } };\n");
    writes("gallery.js", "var gallery = { render: function (root) { root.x = content.texts(); } };\n");
    writes("app.js", "gallery.render(document.body, content.texts());\n");
    writes("theme.css", "body { margin: 0 }\n");
  }
  std::vector<std::string> blocks() {  // the blocks of the runs, in the order they were sent
    std::vector<std::string> out;
    for (std::size_t i = 0; i < model.calls.size(); ++i) {
      const auto t = sent(i);
      for (const char* b : {"app", "content", "gallery", "theme"}) {
        if (base::contains(t, std::string("@view ") + b + " ") && (out.empty() || out.back() != b)) out.emplace_back(b);
      }
    }
    return out;
  }
};

}  // namespace

TEST_CASE("flat: a worker is told where its files lie and gets them and those of the blocks it uses") {
  Site g;
  g.model.tool("dispatch", dispatch("app"));
  g.model.tool("report", report("needs_info"));
  g.model.tool("dispatch", dispatch("gallery"));
  g.model.tool("report", report("needs_info"));
  g.model.tool("escalate", {{"note", "enough"}});
  REQUIRE(g.start().task("more pigs"));
  const auto app = g.sent(1);
  for (const char* w : {"=== index.html\n", "=== app.js\n", "=== gallery:gallery.js\n", "=== theme:theme.css\n", "var gallery = { render", "module.exports"}) {
    CHECK_MESSAGE(base::contains(app, w), w << "\n" << app);
  }
  const auto gallery = g.sent(3);
  CHECK_MESSAGE(base::contains(gallery, "=== gallery.js\n"), gallery);
  CHECK_MESSAGE(base::contains(gallery, "theme:theme.css"), gallery);
  for (const char* w : {"api/", ".hpp", "impl/", "constexpr"}) {
    CHECK_FALSE_MESSAGE(base::contains(gallery, w), w << "\n" << gallery);
    CHECK_FALSE_MESSAGE(base::contains(app, w), w << "\n" << app);
  }
}

TEST_CASE("flat: the worker of the stylesheet gets the pages and scripts whose classes it styles") {
  Site g;
  g.model.tool("dispatch", dispatch("theme"));
  g.model.tool("report", report("needs_info"));
  g.model.tool("escalate", {{"note", "enough"}});
  REQUIRE(g.start().task("a nicer look"));
  const auto t = g.sent(1);
  CHECK_MESSAGE(base::contains(t, "=== app:index.html\n"), t);
  CHECK_MESSAGE(base::contains(t, "=== gallery:gallery.js\nvar gallery"), t);
  CHECK_MESSAGE(base::contains(t, "the class names and ids they use"), t);
}

TEST_CASE("flat: in a plan the stylesheet comes after the blocks it styles") {
  Site g;
  g.cfg.done_needs_change = false;
  g.tests.check_fn = states({whole()});
  g.model.tool("dispatch", dispatch("theme", {"app", "gallery"}));
  for (int i = 0; i < 3; ++i) g.model.tool("report", report("done"));
  REQUIRE(g.start().task("a new look"));
  REQUIRE(g.model.calls.size() == 4);
  CHECK(base::contains(g.sent(1), "=== gallery.js\n"));
  CHECK(base::contains(g.sent(2), "=== index.html\n"));
  CHECK(base::contains(g.sent(3), "=== theme.css\n"));
}

TEST_CASE("flat: expand asks the architect only for groups without children") {
  Design g;
  auto none = g.start().expand("all", true);
  REQUIRE_MESSAGE(none, (none ? "" : none.error().str()));
  CHECK(g.model.calls.empty());
  CHECK_MESSAGE(base::contains(*none, "karkas implement all"), *none);

  Design a;
  a.card("ui", "kind group\n");
  a.model.tool("write_card", {{"block", "ui.menu"}, {"ksl", "@block ui.menu\npurpose the menu\nkind leaf\nthread ui\nfn show(root) -> void\n"}});
  a.model.tool("report", {{"status", "done"}, {"summary", "one child"}});
  auto r = a.start().expand("all", true);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(a.model.calls.size() == 2);
  CHECK_FALSE_MESSAGE(base::contains(a.sent(0), "write api/ headers"), a.sent(0));
  const auto& tools = a.model.calls.at(0).req.tools;
  CHECK(std::none_of(tools.begin(), tools.end(), [](const auto& t) { return t.name == "write_api"; }));
}

TEST_CASE("flat: after L0 the program writes the skeletons and names implement as the next step") {
  Design g;
  auto r = g.start().approve("L0");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_MESSAGE(base::contains(*r, "next: karkas implement all"), *r);
  CHECK_MESSAGE(base::contains(*r, "blocks/app/index.html"), *r);
  CHECK(std::filesystem::exists(g.d / "blocks/gallery/gallery.js"));
  auto api = g.engine->approve("api");
  REQUIRE(api);
  CHECK_FALSE_MESSAGE(base::contains(*api, "CMakeLists.txt"), *api);
  CHECK_MESSAGE(base::contains(*api, "karkas implement all"), *api);

  Design a;
  a.card("ui", "kind group\n");
  auto q = a.start().approve("L0");
  REQUIRE_MESSAGE(q, (q ? "" : q.error().str()));
  CHECK_MESSAGE(base::contains(*q, "next: karkas expand --all"), *q);
}

TEST_CASE("flat: implement needs no frozen api/, sends each block after those it uses and the stylesheet last") {
  Design g;
  g.tests.check_fn = states({whole()});
  g.whole_page();
  auto r = g.start().implement("all");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.model.calls.size() == 8);
  CHECK(g.blocks() == std::vector<std::string>{"content", "gallery", "app", "theme"});
  CHECK_FALSE(base::contains(g.sent(0), "TESTER"));
  CHECK_MESSAGE(base::contains(g.sent(2), "=== content:content.js\nvar content"), g.sent(2));  // what it uses is written by now
  CHECK_MESSAGE(base::contains(g.sent(4), "<script src=\"../gallery/gallery.js\"></script>"), g.sent(4));
  CHECK_MESSAGE(base::contains(g.sent(6), "=== app:index.html"), g.sent(6));
  CHECK(g.tests.checks >= 1);

  // Again: nothing is left to write.
  auto again = g.engine->implement("all");
  REQUIRE(again);
  CHECK(g.model.calls.size() == 8);
}

TEST_CASE("flat: a block whose run ended before its report is marked, and implement takes it again (ADR 0091)") {
  Design g;
  g.tests.check_fn = states({whole()});
  g.cfg.max_steps_worker = 2;
  g.cfg.escalate = {"cheap"};
  g.writes("content.js", "var content = { texts: function () { return ['a']; } };\n");
  // gallery writes its file and never reports: the steps of its run are over.
  g.model.tool("write_file", {{"path", "gallery.js"}, {"content", "var gallery = { render: function (root) { root.x = content.texts(); } };\n"}});
  g.model.tool("read_file", {{"path", "gallery.js"}});
  g.writes("app.js", "gallery.render(document.body, content.texts());\n");
  g.writes("theme.css", "body { margin: 0 }\n");
  auto r = g.start().implement("all");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_MESSAGE(base::contains(*r, "worker gallery: escalated"), *r);
  CHECK_MESSAGE(base::contains(*r, "its run ended on a limit (max_steps)"), *r);
  auto snap = test::open_index(g.d.path())->snapshot();
  REQUIRE(snap.block("gallery") != nullptr);
  CHECK(snap.block("gallery")->status == "needs_review");
  CHECK_MESSAGE(snap.block("gallery")->review.starts_with("unfinished: "), snap.block("gallery")->review);
  CHECK(snap.block("content")->status == "implemented");
  CHECK_MESSAGE(base::contains(analysis::Views(*test::open_index(g.d.path())).status("gallery").value_or(""), "review unfinished: its run ended on a limit"), "");

  // Again: only the unfinished block, and its report takes the mark away.
  const auto before = g.model.calls.size();
  g.model.tool("report", report("done", "nothing was missing"));
  auto again = g.engine->implement("all");
  REQUIRE(again);
  CHECK(g.model.calls.size() == before + 1);
  CHECK(test::open_index(g.d.path())->snapshot().block("gallery")->status == "implemented");
}

TEST_CASE("flat: what implement leaves broken goes to the repair as a ticket") {
  Design g;
  g.tests.check_fn = states({whole()});
  g.writes("content.js", "var content = { texts: function () { return ['a']; } };\n");
  g.writes("gallery.js", "export function render(root) { root.x = content.texts(); }\n");
  g.writes("app.js", "gallery.render(document.body, content.texts());\n");
  g.writes("theme.css", "body { margin: 0 }\n");
  g.model.tool("write_file", {{"path", "blocks/gallery/gallery.js"}, {"content", "var gallery = { render: function (root) { root.x = content.texts(); } };\n"}});
  g.model.tool("report", report("fixed", "a classic script"));
  auto r = g.start().implement("all");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 10, *r);
  CHECK_MESSAGE(base::contains(g.sent(8), "You are the REPAIR agent"), g.sent(8));
  CHECK_MESSAGE(base::contains(g.sent(8), "app: the page loads ../gallery/gallery.js as a classic script"), g.sent(8));
  CHECK_FALSE_MESSAGE(base::contains(g.sent(8), "api/<name>.hpp"), g.sent(8));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
  CHECK_MESSAGE(base::contains(*r, "T-0001"), *r);
}

TEST_CASE("flat: a brief and a review name the files in the folder of the block") {
  Site g;
  g.start();
  auto s = project::load_schema(g.d.path());
  REQUIRE(s);
  auto b = agents::make_brief(g.d.path(), *s, g.cfg, test::open_index(g.d.path())->snapshot(), {}, "app");
  REQUIRE(b);
  CHECK_MESSAGE(base::contains(*b, "blocks/app/app.js\n"), *b);
  CHECK_MESSAGE(base::contains(*b, "blocks/app/index.html\n"), *b);
  CHECK_MESSAGE(base::contains(*b, "blocks/gallery/gallery.js"), *b);
  for (const char* w : {"api/", "headers", "frozen", "block.ksl\n"}) CHECK_FALSE_MESSAGE(base::contains(*b, w), w << "\n" << *b);
  REQUIRE(base::run({{"git", "init", "-q", g.d.path().string()}, g.d.path(), std::chrono::seconds(30)}));  // all files are new
  auto r = agents::make_review(g.d.path(), *s, test::open_index(g.d.path())->snapshot(), "app");
  REQUIRE(r);
  CHECK_MESSAGE(base::contains(*r, "blocks/app/app.js\n"), *r);
  CHECK_FALSE_MESSAGE(base::contains(*r, "frozen api"), *r);
}

TEST_CASE("flat: a block with files in its folder is not removed or merged away as empty") {
  Site g;
  auto s = project::load_schema(g.d.path());
  REQUIRE(s);
  auto r = edit::op_remove_block(*s, "gallery");
  REQUIRE_FALSE(r);
  CHECK_MESSAGE(base::contains(r.error().message, "has code"), r.error().message);
  CHECK_FALSE_MESSAGE(base::contains(r.error().message, "api/"), r.error().message);
}

TEST_CASE("flat: `karkas run` of a page opens the page") {
  Site g;
  auto s = project::load_schema(g.d.path());
  REQUIRE(s);
  auto t = build::run_target(*s, g.cfg);
  CHECK_MESSAGE(t.ok(), t.error);
  CHECK(t.page == g.d.path() / "blocks/app/index.html");
}

TEST_CASE("flat: the pins of a block are its people's, no agent writes them (ADR 0086)") {
  Site g;
  auto s = project::load_schema(g.d.path());
  REQUIRE(s);
  agents::Sandbox worker(*s, "gallery", agents::Role::Worker);
  CHECK(worker.resolve_write("gallery.js"));
  CHECK_FALSE(worker.resolve_write("pins.ksl"));
  auto wide = agents::Sandbox::project_wide(*s, {}, {}, {}, false);
  CHECK(wide.resolve_write("blocks/gallery/gallery.js"));
  CHECK_FALSE(wide.resolve_write("blocks/gallery/pins.ksl"));
}

TEST_CASE("flat: `karkas run` names index.html, not the first page of the folder (ADR 0086)") {
  Site g;
  test::write(g.d / "blocks/app/about.html", "<p>about</p>\n");
  auto s = project::load_schema(g.d.path());
  REQUIRE(s);
  CHECK(build::run_target(*s, g.cfg).page == g.d.path() / "blocks/app/index.html");
}

TEST_CASE("flat: implement hands on what a block needs of others, what stays open becomes a ticket (ADR 0086)") {
  Design g;
  g.tests.check_fn = states({whole()});
  g.writes("content.js", "var content = { texts: function () { return ['a']; } };\n");
  g.model.tool("write_file", {{"path", "gallery.js"}, {"content", "var gallery = { render: function (root) { root.x = content.texts(); } };\n"}});
  auto done = report("done", "the pictures");
  done["left"] = json::array({{{"block", "app"}, {"what", "give render the main element"}}, {{"block", "content"}, {"what", "texts needs a second pig"}}});
  g.model.tool("report", done);
  g.writes("app.js", "gallery.render(document.body, content.texts());\n");
  g.writes("theme.css", "body { margin: 0 }\n");
  g.model.tool("dispatch", dispatch("content"));
  g.writes("content.js", "var content = { texts: function () { return ['a', 'b']; } };\n");
  g.model.tool("close", {{"verdict", "done"}, {"note", "two pigs"}});
  auto r = g.start().implement("all");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 12, *r);
  CHECK_MESSAGE(base::contains(g.sent(4), "give render the main element (asked by gallery)"), g.sent(4));  // app comes later and reads it
  CHECK_MESSAGE(base::contains(g.sent(8), "content: texts needs a second pig (asked by gallery)"), g.sent(8));
  CHECK_FALSE_MESSAGE(base::contains(g.sent(8), "give render the main element"), g.sent(8));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
  CHECK(base::contains(read(g.d / "blocks/content/content.js"), "'b'"));
}

// --- data that comes through a third block (docs/adr/0091) -----------------------------------

namespace {
// The page asks words for the texts and passes them to board; words and board have no link. By name board comes first.
struct Passed : Site {
  explicit Passed(const std::string& notes = "") : Site(false) {
    card("app", "kind entry\nthread ui\ncall board:show\ncall words:texts\n");
    card("board", "kind leaf\nthread ui\nfn show(root, texts) -> void\n");
    card("words", "kind leaf\nthread ui\nfn texts() -> Object\n" + notes);
    std::filesystem::remove_all(d / "blocks/gallery");
    std::filesystem::remove_all(d / "blocks/theme");
  }
  void writes(const std::string& path, const std::string& text) { model.tool("write_file", {{"path", path}, {"content", text}}); }
};
}  // namespace

TEST_CASE("flat: the block that makes the data is written before the one it is passed to, whose worker gets its names (ADR 0091)") {
  Passed g("note texts: { title, mute_on }\n");
  g.writes("words.js", "var words = { texts: function () { return { title: 'Pig', mute_on: 'Sound' }; } };\n");
  g.model.tool("report", report("done"));
  g.writes("board.js", "var board = { show: function (root, texts) { root.a = texts.title; root.b = texts.mute_label; } };\n");
  g.model.tool("report", report("done"));  // told once that nobody gives mute_label
  g.writes("board.js", "var board = { show: function (root, texts) { root.a = texts.title; root.b = texts.mute_on; } };\n");
  g.model.tool("report", report("done"));
  g.writes("app.js", "board.show(document.body, words.texts());\n");
  g.model.tool("report", report("done"));
  auto r = g.start().implement("all");
  REQUIRE(r);
  REQUIRE(g.model.calls.size() >= 8);
  CHECK_MESSAGE(base::contains(g.sent(0), "@view words "), g.sent(0));
  CHECK_MESSAGE(base::contains(g.sent(0), "texts() goes to board as texts of show()"), g.sent(0));
  const auto board = g.sent(2);
  for (const char* w : {"@view board ", "texts of show() is what words:texts() returns (Object)\n  note of words: texts: { title, mute_on }\n", "=== words:words.js ("}) {
    CHECK_MESSAGE(base::contains(board, w), w << "\n" << board);
  }
  CHECK_MESSAGE(base::contains(g.sent(4), "reads mute_label of texts, but words:texts gives no such key"), g.sent(4));
  CHECK_MESSAGE(base::contains(g.sent(6), "@view app "), g.sent(6));
  CHECK_FALSE_MESSAGE(base::contains(*r, "D12"), *r);
}

TEST_CASE("flat: names that do not meet are told to the worker once, then to the entry block, and stay in the result (ADR 0091)") {
  Passed g;
  g.writes("words.js", "var words = { texts: function () { return { title: 'Pig' }; } };\n");
  g.model.tool("report", report("done"));
  g.writes("board.js", "var board = { show: function (root, texts) { root.b = texts.mute_label; } };\n");
  g.model.tool("report", report("done"));
  g.model.tool("report", report("done"));  // it insists
  g.writes("app.js", "board.show(document.body, words.texts());\n");
  g.model.tool("report", report("done"));
  auto r = g.start().implement("all");
  REQUIRE(r);
  REQUIRE(g.model.calls.size() >= 7);
  CHECK_MESSAGE(base::contains(g.sent(5), "pass the data on under the names it reads"), g.sent(5));
  CHECK_MESSAGE(base::contains(*r, "names of data that do not meet (karkas check, D12):\n- board reads mute_label"), *r);
}

TEST_CASE("flat: a worker reads the files of the block whose data it is handed, and writes none of them (ADR 0091)") {
  Passed g;
  write(g.d / "blocks/words/words.js", "var words = {};\n");
  auto s = project::load_schema(g.d.path());
  REQUIRE(s);
  agents::Sandbox board(*s, "board", agents::Role::Worker);
  CHECK(board.source_blocks() == std::vector<std::string>{"words"});
  CHECK(board.resolve_read("words:words.js"));
  CHECK_FALSE(board.resolve_write("words:words.js"));
  CHECK(board.neighbor_blocks().empty());
  CHECK_FALSE(agents::Sandbox(*s, "board", agents::Role::Tester).resolve_read("words:words.js"));
}

TEST_CASE("flat: beside C++ a block in Python is written and tested as Python (T-0022)") {
  if (base::find_in_path("python3") == "python3") return;
  Site g(false);
  test::write(g.d / "project.ksl", "@project two\nlang    cpp python\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  for (const char* gone : {"app", "content", "gallery", "theme"}) std::filesystem::remove_all(g.d / "blocks" / gone);
  g.card("draw", "kind leaf\nthread any\nlang python\nfn make() -> int\ninv make() is 1\n");
  g.card("app", "kind entry\nthread main\n");
  test::write(g.d / "blocks/app/impl/main.cpp", "int main() { return 0; }\n");
  test::write(g.d / "blocks/app/impl/compose.cpp", "");
  const auto s = project::load_schema(g.d.path());
  REQUIRE(s);
  const auto starter = edit::write_skel(*s, "draw");
  REQUIRE(starter);
  CHECK(starter->written == std::vector<std::string>{"blocks/draw/draw.py"});

  g.model.tool("write_file", {{"path", "draw.py"}, {"content", "def make():\n    return 1\n"}});
  g.model.tool("write_file", {{"path", "tests/unit/test_draw.py"}, {"content", "import unittest\nfrom blocks.draw.draw import make\n\nclass Draw(unittest.TestCase):\n    def test_make(self):\n        self.assertEqual(make(), 1)\n"}});
  g.model.tool("test", nlohmann::json::object());
  g.model.tool("report", report("done", "wrote draw.py"));
  const auto r = g.start().implement("draw");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto first = g.sent(0);
  CHECK_MESSAGE(base::contains(first, "=== draw.py"), first);
  for (const char* w : {"api/", "impl/", "doctest"}) CHECK_FALSE_MESSAGE(base::contains(first, w), w << "\n" << first);
  CHECK(std::filesystem::exists(g.d / "blocks/draw/draw.py"));
  CHECK_FALSE(std::filesystem::exists(g.d / "blocks/draw/api"));
  // Its files are its code: no edit of the schema takes them for nothing.
  const auto now = project::load_schema(g.d.path());
  REQUIRE(now);
  const auto gone = edit::op_remove_block(*now, "draw");
  REQUIRE_FALSE(gone);
  CHECK_MESSAGE(base::contains(gone.error().message, "has code in blocks/draw/"), gone.error().message);
}
