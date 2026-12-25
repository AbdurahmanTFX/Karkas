// An error of the cards is no dead end (docs/adr/0086): the architect may not report while its cards have errors, a
// second design corrects them without a new idea, and a ticket has them corrected before its first agent.
#include <doctest/doctest.h>

#include "kk/agents/architect_tools.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/text.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/test/support.hpp"
#include "kk/test/project_setup.hpp"

using namespace kk;
using namespace kk::test;

namespace {

const char* kBrokenApp = "kind entry\nthread ui\ncall gallery:show\nuse theme\n";  // gallery has render, not show
const char* kGoodApp = "@block app\npurpose does app\nkind    entry\nthread  ui\ncall    gallery:render\nuse     theme\n";
const char* kGallery = "@block gallery\npurpose does gallery\nkind    leaf\nthread  ui\nfn      render(root) -> void\nfn      show() -> void\n";

struct Host {
  std::unique_ptr<analysis::Index> idx;
  std::unique_ptr<agents::ArchitectToolHost> host;
  int n = 0;
  Host(const std::filesystem::path& root, const std::string& scope) {
    auto i = analysis::Index::open(root);
    REQUIRE(i);
    idx = std::move(*i);
    REQUIRE(idx->update());
    host = std::make_unique<agents::ArchitectToolHost>(root, *idx, scope, std::set<std::string>{});
  }
  agents::ToolOutcome call(const std::string& tool, const json& in) { return host->call({std::to_string(++n), tool, in.dump()}); }
  agents::ToolOutcome done() { return call("report", {{"status", "done"}}); }
};

void approve_l0(const std::filesystem::path& root) {
  auto s = project::load_schema(root);
  REQUIRE(s);
  REQUIRE(project::StateStore(root).approve_l0(analysis::l0_hash(*s)));
}

}  // namespace

TEST_CASE("card errors: the architect may not report while its cards have errors, three times at most (ADR 0086)") {
  Site g;
  g.card("app", kBrokenApp);
  Host h(g.d.path(), "");
  for (int i = 0; i < 3; ++i) {
    auto r = h.done();
    CHECK(r.is_error);
    CHECK_FALSE(r.terminal);
    CHECK_MESSAGE(base::contains(r.content, "block 'gallery' has no port 'show'"), r.content);
  }
  CHECK(h.done().terminal);  // it cannot: the human reads the errors in the result

  Host again(g.d.path(), "");
  CHECK(again.done().is_error);
  CHECK_FALSE(again.call("write_card", {{"block", "app"}, {"ksl", kGoodApp}}).is_error);
  CHECK(again.done().terminal);

  Host gives_up(g.d.path(), "");
  g.card("app", kBrokenApp);
  CHECK(gives_up.call("report", {{"status", "failed"}}).terminal);
}

TEST_CASE("card errors: a group without children and an error that was there outside the architect's scope hold no report (ADR 0086)") {
  Site g;
  g.card("core", "kind group\n");
  CHECK(Host(g.d.path(), "").done().terminal);

  g.card("app", kBrokenApp);
  Host h(g.d.path(), "core");
  CHECK_FALSE(h.call("write_card", {{"block", "core.calc"}, {"ksl", "@block core.calc\npurpose adds\nkind    leaf\nthread  ui\ncall    gallery:nothing\n"}}).is_error);
  auto r = h.done();
  CHECK(r.is_error);
  CHECK_MESSAGE(base::contains(r.content, "has no port 'nothing'"), r.content);
  CHECK_MESSAGE(!base::contains(r.content, "has no port 'show'"), r.content);
  CHECK_FALSE(h.call("write_card", {{"block", "core.calc"}, {"ksl", "@block core.calc\npurpose adds\nkind    leaf\nthread  ui\n"}}).is_error);
  CHECK(h.done().terminal);
}

TEST_CASE("card errors: design with a text on a project that has its idea and cards keeps the idea, the text is the request (ADR 0086)") {
  Site g;
  g.card("art", "kind group\n");
  g.card("art.pig", "kind leaf\nthread ui\nfn draw() -> void\n");
  g.model.tool("write_card", {{"block", "art.pig"}, {"ksl", "@block art.pig\npurpose draws a pig\nkind    leaf\nthread  ui\nfn      draw(size) -> void\n"}});
  g.model.tool("propose_change", {{"reason", "the theme goes"}, {"diff", "~ @block theme\n+ note dark colours too\n"}});
  auto r = g.start().design("the pig is drawn in a size");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto project = read(g.d / "project.ksl");
  CHECK_MESSAGE(base::contains(project, "a page about pigs"), project);
  CHECK_MESSAGE(!base::contains(project, "in a size"), project);
  const auto asked = g.sent(0);
  CHECK_MESSAGE(base::contains(asked, "The human asks: the pig is drawn in a size"), asked);
  CHECK_MESSAGE(!base::contains(asked, "Write the cards of 3-9 top-level blocks"), asked);
  CHECK(base::contains(read(g.d / "blocks/art/pig/block.ksl"), "draw(size)"));
  CHECK_MESSAGE(base::contains(*r, "proposed C-0001"), *r);
  CHECK_MESSAGE(base::contains(*r, "karkas approve C-0001"), *r);
}

TEST_CASE("card errors: design without a text corrects the cards, and says it when errors are left (ADR 0086)") {
  Site g;
  g.card("app", kBrokenApp);
  g.model.tool("write_card", {{"block", "app"}, {"ksl", kGoodApp}});
  g.model.tool("report", {{"status", "done"}});
  auto r = g.start().design("");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto asked = g.sent(0);
  CHECK_MESSAGE(base::contains(asked, "block 'gallery' has no port 'show'"), asked);
  CHECK_MESSAGE(base::contains(asked, "call    gallery:show"), asked);  // the card as it is
  CHECK_MESSAGE(base::contains(*r, "karkas approve L0"), *r);

  Site left;
  left.card("app", kBrokenApp);
  for (int i = 0; i < 4; ++i) left.model.tool("report", {{"status", "done"}});
  auto q = left.start().design("");
  REQUIRE_MESSAGE(q, (q ? "" : q.error().str()));
  CHECK(left.model.calls.size() == 4);
  CHECK_MESSAGE(base::contains(*q, "the cards still have errors"), *q);
  CHECK_MESSAGE(!base::contains(*q, "karkas approve L0"), *q);
}

TEST_CASE("card errors: a ticket has them corrected while L0 is not approved, and goes on (ADR 0086)") {
  Site g;
  g.cfg.tester_on = false;  // the look at a repair has its own tests (ADR 0100)
  g.card("app", kBrokenApp);
  g.card("empty", "kind group\n");
  g.tests.check_fn = states({whole()});
  g.model.tool("write_card", {{"block", "app"}, {"ksl", kGoodApp}});
  g.model.tool("report", {{"status", "done"}});  // refused: nothing can be built while a group is empty
  g.model.tool("write_card", {{"block", "empty"}, {"ksl", "@block empty\npurpose holds the words\nkind    leaf\nthread  ui\n"}});
  g.model.tool("report", {{"status", "done"}, {"summary", "the call names render"}});
  g.model.tool("dispatch", dispatch("gallery"));
  g.model.tool("write_file", {{"path", "gallery.js"}, {"content", "var gallery = { render: function (root) { root.x = 1; } };\n"}});
  g.model.tool("report", report("fixed"));
  auto r = g.start().debug("the pictures are missing", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 7, g.ticket());
  CHECK_MESSAGE(base::contains(g.sent(0), "You are the ARCHITECT"), g.sent(0));
  CHECK_MESSAGE(base::contains(g.sent(2), "group has no children"), g.sent(2));
  CHECK(base::contains(read(g.d / "blocks/app/block.ksl"), "gallery:render"));
  CHECK_MESSAGE(base::contains(g.ticket(), "the architect corrected the cards"), g.ticket());
  CHECK_MESSAGE(base::contains(g.sent(4), "the pictures are missing"), g.sent(4));
}

TEST_CASE("card errors: with L0 approved the cards are the human's, the message names the way out (ADR 0086)") {
  Site g;
  approve_l0(g.d.path());
  g.card("app", kBrokenApp);
  auto r = g.start().debug("the pictures are missing", {}, "human", "gallery");
  REQUIRE_FALSE(r);
  CHECK(g.model.calls.empty());
  CHECK_MESSAGE(base::contains(r.error().message, "block 'gallery' has no port 'show'"), r.error().message);
  CHECK_MESSAGE(base::contains(r.error().message, "karkas design \""), r.error().message);

  // A ticket limited to other blocks leaves them alone too.
  Site s;
  s.card("app", kBrokenApp);
  auto q = s.start().debug("the pictures are missing", {}, "human", "gallery");
  REQUIRE_FALSE(q);
  CHECK(s.model.calls.empty());
  CHECK_MESSAGE(base::contains(q.error().message, "karkas design \""), q.error().message);
}

TEST_CASE("card errors: with Auto a ticket corrects them after the approval, a frozen contract by a change (ADR 0086)") {
  Site g;
  g.cfg.tester_on = false;  // the look at a repair has its own tests (ADR 0100)
  approve_l0(g.d.path());
  REQUIRE(project::StateStore(g.d.path()).freeze_api("gallery", "h"));
  g.card("app", kBrokenApp);
  g.cfg.auto_approve = true;
  g.tests.check_fn = states({whole()});
  g.model.tool("write_card", {{"block", "gallery"}, {"ksl", kGallery}});  // refused: frozen
  g.model.tool("propose_change", {{"reason", "app shows it"}, {"diff", "~ @block nobody\n+ fn show() -> void\n"}});  // refused: no such block
  g.model.tool("propose_change", {{"reason", "app shows it"}, {"diff", "~ @block gallery\n+ fn show() -> void\n"}});
  g.model.tool("dispatch", dispatch("gallery"));
  g.model.tool("write_file", {{"path", "gallery.js"}, {"content", "var gallery = { render: function (root) {}, show: function () {} };\n"}});
  g.model.tool("report", report("fixed"));
  auto r = g.start().debug("the pictures are missing", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 6, g.ticket());
  CHECK_MESSAGE(base::contains(g.sent(1), "gallery is frozen"), g.sent(1));
  CHECK(base::contains(read(g.d / "blocks/gallery/block.ksl"), "show()"));
  CHECK_MESSAGE(base::contains(g.ticket(), "C-0001 approved automatically"), g.ticket());
  auto st = project::StateStore(g.d.path()).load();
  REQUIRE(st);
  CHECK_FALSE(st->frozen_api.contains("gallery"));
}

TEST_CASE("card errors: what the architect could not correct ends the ticket with the errors, not with a block (ADR 0086)") {
  Site g;
  g.card("app", kBrokenApp);
  for (int i = 0; i < 4; ++i) g.model.tool("report", {{"status", "done"}});
  auto r = g.start().debug("the pictures are missing", {});
  REQUIRE_FALSE(r);
  CHECK(g.model.calls.size() == 4);
  CHECK_MESSAGE(base::contains(r.error().message, "block 'gallery' has no port 'show'"), r.error().message);
  CHECK_MESSAGE(base::contains(g.ticket(), "status  open"), g.ticket());
}

TEST_CASE("card errors: what the architect's own cards leave unsaid is told once (ADR 0091)") {
  Site g;
  Host h(g.d.path(), "");
  CHECK_FALSE(h.call("write_card", {{"block", "words"}, {"ksl", "@block words\npurpose gives the texts\nkind leaf\nthread ui\nfn texts() -> Object\n"}}).is_error);
  auto board = h.call("write_card", {{"block", "board"}, {"ksl", "@block board\npurpose shows " + std::string(100, 'x') + "\nkind leaf\nthread ui\nfn show(root, texts) -> void\n"}});
  CHECK_FALSE(board.is_error);
  CHECK_MESSAGE(base::contains(board.content, "better: purpose is 106 characters long (more than 100)"), board.content);
  auto r = h.done();
  CHECK(r.is_error);
  CHECK_MESSAGE(base::contains(r.content, "W14 words: board gets its texts from texts(), and no note says what is in it"), r.content);
  CHECK(h.done().terminal);
}
