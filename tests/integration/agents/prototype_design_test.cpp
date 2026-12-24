// The prototype (docs/adr/0035): the sketch file, its own problems, and the check — without a
// model — that a schema keeps its blocks and dependencies.
#include <doctest/doctest.h>

#include <filesystem>

#include "kk/agents/engine.hpp"
#include "kk/agents/prototype.hpp"
#include "kk/base/text.hpp"
#include "kk/test/support.hpp"
#include "kk/test/scripted.hpp"

using namespace kk;

TEST_CASE("prototype: the architect keeps the prototype or explains each gap, and offers a variant as a change") {
  test::TempDir d{"proto_design"};
  test::write(d / "project.ksl", "@project calc\nlang    cpp\nstd     c++20\ntest    doctest\n");
  test::ScriptedModel model;
  test::FakeTests tests;
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  auto e = agents::Engine::create(d.path(), test::test_config(), o);
  REQUIRE(e);
  agents::Sketch s;
  s.idea = "calculator on the command line";
  s.blocks = {{"app", "", "entry", 0, 0}, {"parser", "reads an expression", "", 200, 0}, {"calc", "evaluates it", "leaf", 400, 0}};
  s.links = {{"app", "parser", ""}, {"app", "calc", ""}};
  REQUIRE(agents::save_sketch(d.path(), s));
  model.tool("write_card", {{"block", "calc"},
                            {"ksl", "@block calc\npurpose parse and evaluate an expression\nkind    leaf\nthread  main\nfn      eval(string) -> double\n"}});
  model.tool("write_card", {{"block", "app"}, {"ksl", "@block app\npurpose command line\nkind    entry\nthread  main\ncall    calc:eval\n"}});
  model.tool("propose_alternative", {{"title", "a history of results"},
                                     {"reason", "the idea mentions repeating the last result; a leaf keeps it"},
                                     {"diff", "+ @block history\n+ purpose remembers the last results\n+ kind    leaf\n+ thread  main\n"}});
  model.tool("report", {{"status", "done"}, {"summary", "two blocks"}});  // refused: parser is missing, unexplained
  model.tool("report", {{"status", "done"}, {"summary", "two blocks"},
                        {"deviations", "parser: parsing is half of evaluating here, calc does both (one job: a line to a number)"}});
  auto r = (*e)->design("", &s);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(model.calls.size() == 5);
  auto first = test::ScriptedModel::request_text(model.calls[0].req);
  CHECK(base::contains(first, "calculator on the command line"));
  CHECK(base::contains(first, "PROTOTYPE"));
  CHECK(base::contains(first, "block parser \"reads an expression\""));
  CHECK(base::contains(first, "propose_alternative"));
  auto after_refusal = test::ScriptedModel::request_text(model.calls[4].req);
  CHECK(base::contains(after_refusal, "the human's prototype is not kept: block parser is not in the schema"));
  CHECK(base::contains(*r, "prototype: 2/3 blocks kept, 1/2 dependencies kept"));
  CHECK(base::contains(*r, "deviations: parser: parsing is half"));
  CHECK(base::contains(*r, "alternative C-0001 a history of results"));
  CHECK(base::contains(test::read(d / "project.ksl"), "idea    calculator on the command line"));
  CHECK(base::contains(test::read(d / ".karkas/changes/C-0001.ksl"), "from    architect prototype"));
  CHECK_FALSE(std::filesystem::exists(d / "blocks/history"));  // only proposed
  auto saved = agents::load_sketch(d.path());
  REQUIRE(saved);
  CHECK(saved->sent == "design");
}

TEST_CASE("prototype: a group drawn at the top level gets the prototype's dependencies when it is expanded") {
  test::TempDir d{"proto_expand"};
  test::write(d / "project.ksl", "@project calc\nlang    cpp\nstd     c++20\ntest    doctest\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose command line\nkind    entry\nthread  main\n");
  test::write(d / "blocks/core/block.ksl", "@block core\npurpose arithmetic\nkind    group\n");
  agents::Sketch s;
  s.blocks = {{"app", "", "entry", 0, 0}, {"core", "", "group", 200, 0}};
  s.links = {{"app", "core", "expressions"}};
  s.sent = "design";
  REQUIRE(agents::save_sketch(d.path(), s));
  test::ScriptedModel model;
  test::FakeTests tests;
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  auto e = agents::Engine::create(d.path(), test::test_config(), o);
  REQUIRE(e);
  model.tool("report", {{"status", "done"}});
  REQUIRE((*e)->expand("core", false));
  auto task = test::ScriptedModel::request_text(model.calls[0].req);
  CHECK(base::contains(task, "The human's prototype also asks for these dependencies of core"));
  CHECK(base::contains(task, "app -> core (expressions)"));
}
