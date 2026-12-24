// The designer (docs/adr/0093): after the work it looks at screenshots of the program; what it finds goes back to the code.
#include <fmt/format.h>

#include <algorithm>

#include "kk/agents/design_tools.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/paths.hpp"
#include "kk/test/project_setup.hpp"

using namespace kk;
using namespace kk::test;

namespace {

#ifndef _WIN32
// A screenshot command that writes the start of a PNG: no browser takes part.
constexpr const char* kFakeShot = "printf '\\211PNG\\r\\n\\032\\n' > {out}";
#endif

// The page of three blocks, written by one agent (the builder), with a designer that sees fake screenshots.
struct Page : Site {
  explicit Page(bool written = true) : Site(written) {
    cfg.one_session_blocks = 12;
    cfg.designer_on = true;
#ifndef _WIN32
    cfg.design_command = kFakeShot;
#endif
  }
  void builder_writes(const std::string& text) {
    model.tool("write_file", {{"path", "blocks/gallery/gallery.js"}, {"content", text}});
    model.tool("report", report("done", "the gallery: " + text));
  }
  void shot(const json& size = json::object()) { model.tool("screenshot", size); }
  void looks_fine() {
    shot();
    shot({{"width", 390}, {"height", 844}});
    model.tool("report", {{"status", "ok"}, {"summary", "three pigs, readable at both widths"}});
  }
  void finds(const std::string& what, int look = 1) {
    shot();
    model.tool("report", {{"status", "defects"},
                          {"summary", "the pigs overlap"},
                          {"defects", {{{"block", "gallery"}, {"what", what}, {"shot", fmt::format("{}-1-1280x800.png", look)}}}}});
  }
  // The request of the call that starts with `who` ("You are the DESIGNER").
  std::vector<std::size_t> calls_of(const std::string& who) {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < model.calls.size(); ++i) {
      if (base::contains(sent(i), who) && model.calls[i].req.messages.size() == 1) out.push_back(i);
    }
    return out;
  }
};

project::Schema schema_of(const fs::path& root) {
  auto s = project::load_schema(root);
  REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
  return *s;
}

}  // namespace

#ifndef _WIN32

TEST_CASE("designer: its report needs a screenshot, names a block with code and a screenshot it took") {
  Site g;
  build::ShotTarget t;
  t.root = g.d.path();
  t.command = kFakeShot;
  t.shown = "the page";
  agents::DesignToolHost host(schema_of(g.d.path()), t, g.d.path() / ".karkas/design/T-0001", "1-");
  auto early = host.call({"r1", "report", R"({"status": "ok", "summary": "fine"})"});
  CHECK(early.is_error);
  CHECK_MESSAGE(base::contains(early.content, "take a screenshot first"), early.content);

  auto shot = host.call({"s1", "screenshot", R"({"width": 390, "height": 844})"});
  REQUIRE_MESSAGE(!shot.is_error, shot.content);
  REQUIRE(shot.images.size() == 1);
  CHECK(shot.images[0].media_type == "image/png");
  CHECK(shot.images[0].data == "iVBORw0KGgo=");
  CHECK(shot.images[0].path == (g.d.path() / ".karkas/design/T-0001/1-1-390x844.png").string());
  CHECK(base::contains(shot.content, "screenshot 1-1-390x844.png: 390x844, 2000 ms after the start of the page"));

  auto nowhere = host.call({"r2", "report", R"({"status": "defects", "summary": "x", "defects": [{"block": "nowhere", "what": "too dark"}]})"});
  CHECK(nowhere.is_error);
  CHECK_MESSAGE(base::contains(nowhere.content, "nowhere is no block with code; name the one that draws it: app, gallery, theme"), nowhere.content);
  auto other = host.call({"r3", "report", R"({"status": "defects", "summary": "x", "defects": [{"block": "theme", "what": "too dark", "shot": "9.png"}]})"});
  CHECK(other.is_error);
  CHECK_MESSAGE(base::contains(other.content, "9.png is none of your screenshots: 1-1-390x844.png"), other.content);
  CHECK(host.call({"r4", "report", R"({"status": "defects", "summary": "x"})"}).is_error);
  CHECK_FALSE(host.report());

  auto done = host.call({"r5", "report", R"({"status": "defects", "summary": "dark", "defects": [{"block": "theme", "what": "too dark"}]})"});
  CHECK(done.terminal);
  REQUIRE(host.report());
  CHECK(host.report()->defects.at(0).block == "theme");
  // It writes nothing: no tool of it does.
  const auto tools = host.tools();
  CHECK(std::none_of(tools.begin(), tools.end(), [](const agents::Tool& x) { return x.name == "write_file" || x.name == "edit_file"; }));
}

TEST_CASE("designer: a ticket of a page ends with a look at its screenshots, the pictures go to the model (ADR 0093)") {
  Page g;
  g.builder_writes("three pigs");
  g.looks_fine();
  auto r = g.start().task("three pigs");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto designer = g.calls_of("You are the DESIGNER");
  REQUIRE(designer.size() == 1);
  const auto first = g.sent(designer[0]);
  for (const char* w : {"idea a page about pigs", "gallery: does gallery", "blocks/gallery/gallery.js", "--- what was asked\nthree pigs",
                        "blocks/app/index.html"}) {
    CHECK_MESSAGE(base::contains(first, w), w << "\n" << first);
  }
  // The answer to its first screenshot carries the picture.
  const auto& after = g.model.calls.at(designer[0] + 1).req.messages.back().content;
  REQUIRE_FALSE(after.empty());
  REQUIRE(after[0].images.size() == 1);
  CHECK(after[0].images[0].data == "iVBORw0KGgo=");
  CHECK(g.model.calls.at(designer[0]).tier == "medium");
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "designer: the picture is in order: three pigs, readable at both widths (2 screenshot(s) in .karkas/design/T-0001)"), t);
  CHECK(base::contains(t, "designer     at=root"));
  CHECK(base::contains(t, "status  closed"));
  CHECK(fs::exists(g.d / ".karkas/design/T-0001/1-2-390x844.png"));
}

TEST_CASE("designer: what it finds goes to the builder and it looks again, after two fixes what is left is said (ADR 0093)") {
  Page g;
  g.builder_writes("three pigs");
  g.finds("the pigs overlap at 1280 px: 16 px between them");
  g.builder_writes("three pigs, 16 px apart");
  g.finds("the second row still overlaps", 2);
  g.builder_writes("three pigs in one row");
  g.finds("the row leaves the window at 390 px", 3);
  auto r = g.start().task("three pigs");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto builders = g.calls_of("You are the BUILDER");
  REQUIRE(builders.size() == 3);
  CHECK_MESSAGE(base::contains(g.sent(builders[1]), "The designer looked at screenshots of the finished program (look 1)"), g.sent(builders[1]));
  CHECK(base::contains(g.sent(builders[1]), "- gallery: the pigs overlap at 1280 px: 16 px between them (seen on 1-1-1280x800.png)"));
  const auto designer = g.calls_of("You are the DESIGNER");
  REQUIRE(designer.size() == 3);
  CHECK_MESSAGE(base::contains(g.sent(designer[1]), "--- look 2: since your last look\nlook 1 found: gallery: the pigs overlap"), g.sent(designer[1]));
  CHECK(base::contains(g.sent(designer[2]), "look 2 found: gallery: the second row still overlaps"));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "designer: left after 2 fixes: gallery: the row leaves the window at 390 px"), t);
  CHECK(base::contains(t, "files   design: blocks/gallery/gallery.js"));
  CHECK(base::contains(t, "status  closed"));
  CHECK(g.tests.checks >= 4);  // before, after the work, after each fix
}

TEST_CASE("designer: a fixed picture closes the ticket after the check of the whole project (ADR 0093)") {
  Page g;
  g.builder_writes("three pigs");
  g.finds("the pigs overlap");
  g.builder_writes("three pigs, 16 px apart");
  g.looks_fine();
  auto r = g.start().task("three pigs");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "designer: the picture is in order after 1 fix(es)"), t);
  CHECK_MESSAGE(base::contains(t, "verify  \"the whole project: tests ok"), t);
  CHECK(base::contains(t, "status  closed"));
}

TEST_CASE("designer: what it has fixed after the repair of a bug was tried needs no second try (ADR 0093, 0100)") {
  Page g;
  g.builder_writes("three pigs");
  g.model.tool("report", {{"status", "done"}, {"fix", "read every caller"}});  // the tester of the repair
  g.finds("the pigs overlap");
  g.builder_writes("three pigs, 16 px apart");
  g.looks_fine();
  auto r = g.start().debug("two pigs instead of three", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.calls_of("You are the TESTER of a repair").size() == 1);
  CHECK(g.calls_of("You are the DESIGNER").size() == 2);
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("designer: a fix that breaks the project ends the looks, the ticket closes only when it is whole again (ADR 0093)") {
  Page g;
  // Before the ticket, after the builder, after the fix (broken), the close check (broken), after the repair (whole).
  build::TestRun broken;
  broken.build_ok = true;
  broken.ok = false;
  broken.broken = {"gallery"};
  broken.text = "gallery: 1 test fails\n";
  g.tests.check_fn = states({whole(), whole(), broken, broken, whole()});
  g.builder_writes("three pigs");
  g.finds("the pigs overlap");
  g.builder_writes("three pigs, broken");
  g.model.tool("write_file", {{"path", "blocks/gallery/gallery.js"}, {"content", "var gallery = { render: function (root) { return 3; } };\n"}});
  g.model.tool("report", report("fixed", "the test passes again"));
  auto r = g.start().task("three pigs");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "designer: after the fix of the picture the project is not whole"), t);
  CHECK(g.calls_of("You are the DESIGNER").size() == 1);  // it does not look at a broken program
  CHECK(base::contains(t, "repair"));
  CHECK(base::contains(t, "status  closed"));
}

TEST_CASE("designer: switched off, or nothing to look at, no model looks (ADR 0093)") {
  Page off;
  off.cfg.designer_on = false;
  off.builder_writes("three pigs");
  REQUIRE(off.start().task("three pigs"));
  CHECK(off.model.calls.size() == 2);
  CHECK_FALSE(base::contains(off.ticket(), "designer"));

  Page none;
  none.cfg.design_command.clear();
  none.cfg.design_browser = (none.d.path() / "no-such-browser").string();
  none.builder_writes("three pigs");
  REQUIRE(none.start().task("three pigs"));
  CHECK(none.model.calls.size() == 2);
  CHECK_MESSAGE(base::contains(none.ticket(), "designer: nothing to look at: [design] browser"), none.ticket());
  CHECK(base::contains(none.ticket(), "status  closed"));

  Page named;  // the human gave the request to the tester: no look at the picture
  named.model.tool("report", report("done", "a test of the gallery"));
  REQUIRE(named.start().task("a test of the gallery", "gallery", "tester"));
  CHECK(named.calls_of("You are the DESIGNER").empty());
}

TEST_CASE("designer: a stop during its look leaves the ticket open (ADR 0093)") {
  Page g;
  g.builder_writes("three pigs");
  g.model.then([&](const models::Request&) {
    base::request_cancel();
    return test::tool_response("screenshot", json::object());
  });
  g.model.tool("report", {{"status", "ok"}, {"summary", "never reached"}});
  auto r = g.start().task("three pigs");
  base::reset_cancel();
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "cancelled");
  CHECK_MESSAGE(base::contains(g.ticket(), "status  open"), g.ticket());
  CHECK(base::contains(g.ticket(), "stopped by the user at root (designer)"));
}

TEST_CASE("designer: implement of a page ends with a look at it (ADR 0093)") {
  Page g(false);
  g.model.tool("write_file", {{"path", "blocks/app/index.html"},
                              {"content", "<!doctype html>\n<link rel=\"stylesheet\" href=\"../theme/theme.css\">\n"
                                          "<script src=\"../gallery/gallery.js\"></script>\n<script src=\"app.js\"></script>\n"}});
  g.model.tool("write_file", {{"path", "blocks/app/app.js"}, {"content", "gallery.render(document.body);\n"}});
  g.model.tool("write_file", {{"path", "blocks/gallery/gallery.js"}, {"content", "var gallery = { render: function (root) { root.x = 1; } };\n"}});
  g.model.tool("write_file", {{"path", "blocks/theme/theme.css"}, {"content", "body { margin: 0 }\n"}});
  g.model.tool("report", report("done"));
  g.looks_fine();
  auto r = g.start().implement("all");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_MESSAGE(base::contains(*r, "designer: the picture is in order: three pigs, readable at both widths (2 screenshot(s) in .karkas/design/implement)"), *r);
  const auto designer = g.calls_of("You are the DESIGNER");
  REQUIRE(designer.size() == 1);
  CHECK(base::contains(g.sent(designer[0]), "Write the program of the idea: a page about pigs"));
}

#endif
