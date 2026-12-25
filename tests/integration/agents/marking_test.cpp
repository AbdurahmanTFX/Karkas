// Formulas written by a model (docs/adr/0095): part by part, checked by the program, and kept by whoever changes the code.
#include <atomic>
#include <cstddef>
#include <stdexcept>
#include <string>

#include "kk/agents/asking.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/marking_options.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/text.hpp"
#include "kk/test/git_repo.hpp"
#include "kk/test/json_schema.hpp"
#include "kk/test/small_lib.hpp"

using namespace kk;
using namespace kk::test;
using base::contains;

TEST_CASE("marking: suppliers before those who use them, each part from its own code and what the others guarantee (ADR 0095)") {
  Lib g;
  g.table();
  g.frame();
  g.main_part();
  const auto text = g.marked();
  INFO(text);
  REQUIRE(g.model.calls.size() == 3);
  CHECK(g.model.calls[0].tier == "cheap");
  const auto first = g.sent(0), second = g.sent(1);
  CHECK(contains(first, "You write the FORMULA"));
  CHECK(contains(first, "decodes(in)"));                 // the predicates
  CHECK(contains(first, "int body_of_build"));           // its code
  CHECK(contains(first, "the table is whole"));          // what its card promises
  CHECK(contains(first, "other types: colour, frame, order"));
  CHECK_FALSE(contains(first, "secret_of_read = "));     // no code of another part
  CHECK(contains(second, "int secret_of_read"));
  CHECK(contains(second, "G1 builds(table)"));
  CHECK_FALSE(contains(second, "body_of_build"));
  CHECK(contains(g.card_of("fse"), "give    fse.G1 builds(table) ev=build_table at="));
  CHECK(contains(g.card_of("read"), "need    read.A1 builds(table)"));
  CHECK(contains(g.card_of("read"), "rely=A1"));
  CHECK(contains(text, "fse:fse  +G1"));
  CHECK(contains(text, "read:read  +A1 +G1"));
  CHECK(contains(text, "3 parts"));
  CHECK(contains(g.model.calls[0].req.meta_json, "marker"));
  // What has a formula that is in order is not asked about again.
  g.model.calls.clear();
  CHECK(contains(g.marked(), "nothing to do"));
  CHECK(g.model.calls.empty());
}

TEST_CASE("marking: a wrong formula goes back with what is wrong, after two repeats the part is given up and the next goes on") {
  Lib g;
  g.formula({{"gives", {{{"claim", "builds(tabel)"}, {"evidence", {"build_table"}}}}}});
  g.table();
  for (int i = 0; i < 3; ++i) g.formula({{"gives", {{{"claim", "decodes(frame)"}, {"evidence", {"no_such_function"}}}}}});
  g.main_part();
  const auto text = g.marked();
  INFO(text);
  REQUIRE(g.model.calls.size() == 6);
  CHECK(contains(g.sent(1), "unknown word 'tabel'"));
  CHECK(contains(g.sent(4), "no_such_function"));
  CHECK(contains(g.card_of("fse"), "builds(table)"));
  CHECK_FALSE(contains(g.card_of("read"), "give"));
  CHECK(contains(text, "read:read  not written"));
  CHECK(contains(text, "no_such_function"));
  CHECK(contains(text, "2 of 3 parts"));
}

TEST_CASE("marking: a formula that says nothing is none") {
  Lib g;
  g.formula(json::object());
  g.table();
  (void)g.marked({.what = "fse"});
  CHECK(g.model.calls.size() == 2);
  CHECK(contains(g.sent(1), "says nothing"));
}

TEST_CASE("marking: the budget stops it between two parts and what is left is named") {
  Lib g;
  g.cfg.spec.budget_tokens = 100;  // an answer of the script is 100 tokens in and 20 out
  g.table();
  const auto text = g.marked();
  INFO(text);
  CHECK(g.model.calls.size() == 1);
  CHECK(contains(text, "fse:fse  +G1"));
  CHECK(contains(text, "left"));
  CHECK(contains(text, "app:app"));
  CHECK(contains(text, "read:read"));
  CHECK(contains(text, "budget"));
  // At most so many parts, by the options.
  Lib h;
  h.table();
  CHECK(contains(h.marked({.parts = 1}), "left"));
  CHECK(h.model.calls.size() == 1);
}

TEST_CASE("marking: a second model looks at the formula and the first one answers, so many rounds as the config says") {
  Lib g;
  g.cfg.spec.critic_rounds = 2;
  g.formula({{"gives", {{{"claim", "builds(table)"}, {"evidence", {"build_table"}}}}}});
  g.model.tool("remarks", {{"remarks", {{{"claim", "G1"}, {"issue", "nonsense"}, {"suggestion", "x"}}}}});
  g.model.tool("remarks", {{"remarks", {{{"claim", "new"}, {"issue", "missing"}, {"suggestion", "the order of the symbols is kept too"}}}}});
  g.formula({{"gives", {{{"claim", "keeps(order)"}, {"evidence", {"sort_table"}}}}}});
  g.model.tool("remarks", {{"remarks", json::array()}});
  const auto text = g.marked({.what = "fse"});
  INFO(text);
  REQUIRE(g.model.calls.size() == 5);
  CHECK(contains(g.sent(1), "You check the FORMULA"));
  CHECK(contains(g.sent(1), "G1 builds(table)"));
  CHECK(contains(g.sent(2), "too_weak"));  // the issues there are
  CHECK(contains(g.sent(3), "the order of the symbols is kept too"));
  CHECK(contains(g.model.calls[1].req.meta_json, "critic"));
  CHECK(contains(g.card_of("fse"), "fse.G1 builds(table)"));  // an answer to remarks changes what it names
  CHECK(contains(g.card_of("fse"), "fse.G2 keeps(order)"));
}

TEST_CASE("marking: after a change only the guarantees over the changed code are asked about, with that code") {
  Lib g;
  g.table();
  g.frame();
  g.main_part();
  (void)g.marked();
  g.formula({{"gives", {{{"claim", "builds(table)"}, {"evidence", {"build_table"}}}, {{"claim", "keeps(order)"}, {"evidence", {"sort_table"}}}}}});
  (void)g.marked({.what = "fse", .again = true});
  g.model.calls.clear();
  auto code = read(g.d / "blocks/fse/impl/fse.cpp");
  write(g.d / "blocks/fse/impl/fse.cpp", base::replace_all(code, "return n * 2;", "return n * 3;"));
  g.formula({{"holds", {"G2"}}});
  const auto text = g.marked({.behind = true});
  INFO(text);
  REQUIRE(g.model.calls.size() == 1);
  const auto sent = g.sent(0);
  CHECK(contains(sent, "G2 keeps(order)"));
  CHECK(contains(sent, "The code under G2 changed"));
  CHECK(contains(sent, "return n * 3;"));
  CHECK_FALSE(contains(sent, "body_of_build"));          // the other function by its head
  CHECK(contains(sent, "int build_table(int n)"));
  CHECK(contains(g.card_of("fse"), "fse.G1 builds(table)"));  // nobody spoke of it: it stays
  CHECK(contains(text, "fse:fse"));
  g.model.calls.clear();
  CHECK(contains(g.marked({.behind = true}), "nothing to do"));
}

TEST_CASE("marking: parts that do not wait for each other are asked about side by side") {
  Lib g;
  g.cfg.max_parallel_agents = 2;
  g.card("one", "kind leaf\nthread any\nfn build_table(n) -> int\n");
  write(g.d / "blocks/one/api/one.hpp", "#pragma once\nint build_one(int n);\n");
  write(g.d / "blocks/one/impl/one.cpp", "#include \"one.hpp\"\nint build_one(int n) { return n; }\n");
  for (int i = 0; i < 4; ++i) {
    g.model.then([](const models::Request& r) {
      const auto t = ScriptedModel::request_text(r);
      if (contains(t, "## part one:one")) return tool_response("formula", {{"gives", {{{"claim", "builds(table)"}, {"evidence", {"build_one"}}}}}});
      if (contains(t, "## part fse:fse")) return tool_response("formula", {{"gives", {{{"claim", "builds(table)"}, {"evidence", {"build_table"}}}}}});
      if (contains(t, "## part read:read")) return tool_response("formula", {{"gives", {{{"claim", "decodes(frame)"}, {"evidence", {"read_frame"}}}}}});
      return tool_response("formula", {{"needs", {{{"claim", "decodes(frame)"}}}}});
    });
  }
  const auto text = g.marked();
  INFO(text);
  CHECK(contains(text, "4 parts"));
  CHECK(contains(g.card_of("one"), "one.G1 builds(table)"));
  CHECK(contains(g.card_of("app"), "app.A1 decodes(frame)"));
}

TEST_CASE("marking: what it would take is told without a model, no card changes") {
  Lib g;
  const auto before = g.card_of("fse");
  auto r = g.start().mark_estimate({});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  INFO(*r);
  CHECK(g.model.calls.empty());
  CHECK(contains(*r, "3 parts"));
  CHECK(contains(*r, "m-cheap"));
  CHECK(contains(*r, "$0.0"));
  CHECK(r->find("fse:fse") < r->find("read:read"));
  CHECK(r->find("read:read") < r->find("app:app"));
  CHECK(g.card_of("fse") == before);
  CHECK_FALSE(g.start().mark_estimate({.what = "nowhere"}).has_value());
  // It is what is sent then: with the description of the tool the model answers with.
  g.table();
  (void)g.marked({.what = "fse"});
  REQUIRE(g.model.calls.size() == 1);
  const auto line = r->substr(r->find("fse:fse"));
  const auto said = std::stod(line.substr(line.find('~') + 1));
  CHECK(said == doctest::Approx(static_cast<double>(g.weight(0))).epsilon(0.03));
}

TEST_CASE("marking: working out the price of a large project can be stopped") {
  Lib g;
  auto& e = g.start();
  base::request_cancel();  // what the CLI's signal handler does
  const auto r = e.mark_estimate({});
  base::reset_cancel();
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "cancelled");
}

TEST_CASE("marking: where a client answers, the model of karkas.toml and its price are not named, and a model without a price costs no $0") {
  Lib g;
  g.cfg.agents_mode = "mcp";
  auto r = g.start().mark_estimate({});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(contains(*r, "3 parts"));
  CHECK(contains(*r, "an MCP client (mode mcp)"));
  CHECK_FALSE(contains(*r, "m-cheap"));
  CHECK_FALSE(contains(*r, "$"));
  g.table();
  g.frame();
  g.main_part();
  const auto text = g.marked();  // nor after it, by the price of a model that was not asked
  INFO(text);
  CHECK(contains(text, "tokens in"));
  CHECK_FALSE(contains(text, "$"));
  write(g.d / "blocks/fse/impl/fse.cpp", "#include \"fse.hpp\"\nint build_table(int n) { return n + 1; }\n");
  g.cfg.agents_mode = "api";
  g.cfg.models["cheap"] = {"mcp", "Claude Code"};
  r = g.start().mark_estimate({});
  REQUIRE(r);
  CHECK(contains(*r, "Claude Code"));
  CHECK_FALSE(contains(*r, "$"));
  g.cfg.models["cheap"] = {"openai_compat", "nobody-knows-it"};
  r = g.start().mark_estimate({});
  REQUIRE(r);
  CHECK(contains(*r, "cheap = nobody-knows-it, no price is known for it"));
}

TEST_CASE("marking: code nobody uses, tests or changed for a year costs nothing until somebody names it") {
  Lib g;
  g.card("old", "kind leaf\nthread any\nfn paint(n) -> int\n");
  write(g.d / "blocks/old/api/old.hpp", "#pragma once\nint paint(int n);\n");
  write(g.d / "blocks/old/impl/old.cpp", "#include \"old.hpp\"\nint paint(int n) { return n; }\n");
  git(g.d.path(), {"init", "-q"});
  (void)commit(g.d.path(), "all of it", "2020-01-31T12:00:00");
  const auto said = g.start().mark_estimate({});
  REQUIRE(said);
  CHECK(contains(*said, "3 parts"));
  CHECK(contains(*said, "cold"));
  g.table();
  g.frame();
  g.main_part();
  auto text = g.marked();
  INFO(text);
  CHECK(g.model.calls.size() == 3);
  CHECK(contains(text, "cold, left out"));
  CHECK(contains(text, "name one to mark it: old:old\n"));
  text = g.marked();
  CHECK(contains(text, "nothing to do"));
  CHECK(contains(text, "old:old"));
  CHECK_FALSE(contains(g.marked({.about = "paint"}), "+G1"));
  CHECK(g.model.calls.size() == 3);
  g.formula({{"gives", {{{"claim", "computes(colour)"}, {"evidence", {"paint"}}}}}});
  CHECK(contains(g.marked({.what = "old"}), "old:old  +G1"));
  // Somebody wanted its formula, so another model writes it too (ADR 0097).
  const auto again = g.start().mark_estimate({.afresh = true});
  REQUIRE(again);
  INFO(*again);
  CHECK(contains(*again, "4 formulas that were there are dropped first"));
  CHECK(contains(*again, "the formulas of 4 parts"));
  CHECK_FALSE(contains(*again, "cold"));
}

TEST_CASE("marking: a part larger than a model gets to read is not sent") {
  Lib g;
  g.cfg.spec.slice_tokens = 20;
  const auto text = g.marked({.what = "fse"});
  INFO(text);
  CHECK(g.model.calls.empty());
  CHECK(contains(text, "slice_tokens"));
}

TEST_CASE("marking: a worker that changed code under a guarantee says whether it holds before its report is taken") {
  Lib g;
  g.all();
  const auto file = std::string("impl/fse.cpp");
  g.model.tool("edit_file", {{"path", file}, {"old", "int body_of_build = sort_table(n);"}, {"new", "int body_of_build = sort_table(n) + 1;"}});
  g.model.tool("report", report("fixed"));
  auto said = report("fixed");
  said["formula"] = {{{"part", "fse"}, {"holds", {"G1"}}}};
  g.model.tool("report", said);
  const auto out = g.engine->run_worker("fse", "", "the table is one too small");
  CHECK(out.status == "fixed");
  REQUIRE(g.model.calls.size() == 3);
  const auto first = g.sent(0);
  CHECK(contains(first, "what the parts of the block guarantee"));
  CHECK(contains(first, "fse.G1 builds(table)  (build_table)"));
  const auto asked = g.sent(2);
  CHECK(contains(asked, "The code under these guarantees changed"));
  CHECK(contains(asked, "- fse:fse.G1 builds(table)  ev=build_table"));
  CHECK_FALSE(contains(g.marked({.behind = true}), "fse"));  // nothing is behind
}

TEST_CASE("marking: a guarantee somebody relies on that goes is told, once") {
  Lib g;
  g.all();
  g.model.tool("edit_file", {{"path", "impl/fse.cpp"}, {"old", "int body_of_build = sort_table(n);"}, {"new", "int body_of_build = 0;"}});
  auto said = report("done");
  said["formula"] = {{{"part", "fse"}, {"gives", {{{"id", "G1"}, {"claim", "builds(order)"}, {"evidence", {"build_table"}}}}}}};
  g.model.tool("report", said);
  g.model.tool("report", report("done"));
  CHECK(g.engine->run_worker("fse", "", "no table any more").status == "done");
  REQUIRE(g.model.calls.size() == 3);
  const auto told = g.sent(2);
  CHECK(contains(told, "Nobody guarantees any more what these rely on"));
  CHECK(contains(told, "read:read.A1 builds(table)"));
  CHECK(contains(g.card_of("fse"), "fse.G1 builds(order)"));
}

TEST_CASE("marking: the worker is not asked when the project says so, nor when the code of no guarantee changed") {
  Lib g;
  g.all();
  g.cfg.spec.worker_says = false;
  g.model.tool("edit_file", {{"path", "impl/fse.cpp"}, {"old", "n * 2"}, {"new", "n * 4"}});
  g.model.tool("report", report("done"));
  CHECK(g.start().run_worker("fse", "", "faster").status == "done");
  CHECK(g.model.calls.size() == 2);

  Lib h;
  h.all();
  h.model.tool("write_file", {{"path", "tests/unit/a.cpp"}, {"content", "int a;\n"}});
  h.model.tool("report", report("done"));
  CHECK(h.engine->run_worker("fse", "", "a test").status == "done");
  CHECK(h.model.calls.size() == 2);
}

TEST_CASE("marking: an imported block, its code in files of its own project, gets its formula like any other") {
  Lib g;
  g.card("old", "kind leaf\nthread any\nfiles src/old.cpp\n");
  write(g.d / "src/old.cpp", "int old_order(int n) { return n; }\n");
  g.formula({{"gives", {{{"claim", "keeps(order)"}, {"evidence", {"old_order"}}}}}});
  const auto text = g.marked({.what = "old"});
  INFO(text);
  REQUIRE(g.model.calls.size() == 1);
  CHECK(contains(g.card_of("old"), "old.G1 keeps(order) ev=old_order"));
}

TEST_CASE("marking: a server that holds the answer to a schema gets one of this part: the predicates with their words, its functions, its lines (ADR 0097)") {
  Lib g;
  g.cfg.models["cheap"].provider = "openai_compat";
  g.cfg.models["cheap"].answers = "schema";
  g.table();
  g.frame();
  g.main_part();
  (void)g.marked();
  REQUIRE(g.model.calls.size() == 3);
  auto held = [&](std::size_t call) { return json::parse(g.model.calls[call].req.answer_schema_json); };
  auto give = [](const std::string& claim, json evidence = {"build_table"}) { return json{{"gives", {{{"claim", claim}, {"evidence", std::move(evidence)}}}}}; };
  const auto first = held(0);
  CHECK(misfit(first, give("builds(table)")).empty());
  CHECK(misfit(first, give("displays(table, order) @wide @new_one", {"build_table", "sort_table"})).empty());
  for (const auto* wrong : {"built(table)", "builds(table, order)", "displays(table)", "builds(Table)", "builds(table) when wide", "builds(table) and more", ""}) {
    CAPTURE(wrong);
    CHECK_FALSE(misfit(first, give(wrong)).empty());
  }
  CHECK_FALSE(misfit(first, give("builds(table)", {"read_frame"})).empty());  // of another part
  CHECK_FALSE(misfit(first, give("builds(table)", json::array())).empty());
  CHECK(misfit(first, {{"needs", {{{"claim", "reads(order)"}, {"by", "outside"}}}}, {"words", {{{"name", "wide"}, {"kind", "cond"}, {"text", "more than one"}}}}}).empty());
  CHECK_FALSE(misfit(first, {{"needs", {{{"claim", "reads(order)"}, {"by", "somebody"}}}}}).empty());
  CHECK_FALSE(misfit(first, {{"holds", {"G1"}}}).empty());  // it has no line yet
  CHECK_FALSE(misfit(first, {{"remark", "x"}}).empty());

  // After a change: only its own lines can hold, change or go, and a line that is there keeps its evidence unsaid.
  g.model.calls.clear();
  write(g.d / "blocks/read/impl/read.cpp", "#include \"read.hpp\"\n#include \"fse.hpp\"\nint read_frame(int n) { return build_table(n) + 1; }\n");
  g.formula({{"holds", {"G1"}}});
  (void)g.marked({.behind = true});
  REQUIRE(g.model.calls.size() == 1);
  const auto then = held(0);
  CHECK(misfit(then, {{"whole", false}, {"holds", {"G1"}}, {"gone", {"A1"}}}).empty());
  CHECK(misfit(then, {{"gives", {{{"id", "G1"}, {"claim", "keeps(frame)"}, {"rely", "A1 & (G1 | A1)"}}}}}).empty());
  CHECK_FALSE(misfit(then, {{"holds", {"G2"}}}).empty());
  CHECK_FALSE(misfit(then, {{"holds", {"A1"}}}).empty());
  CHECK_FALSE(misfit(then, {{"gives", {{{"id", "G7"}, {"claim", "keeps(frame)"}}}}}).empty());
  CHECK_FALSE(misfit(then, {{"gives", {{{"claim", "keeps(frame)"}, {"rely", "builds(table)"}}}}}).empty());
  CHECK_FALSE(misfit(then, {{"whole", true}}).empty());

  // Whoever is told of tools gets the tool as it was.
  g.model.calls.clear();
  g.cfg.models["cheap"].answers = "tools";
  g.table();
  (void)g.marked({.what = "fse", .again = true});
  REQUIRE(g.model.calls.size() == 1);
  CHECK(g.model.calls[0].req.answer_schema_json.empty());
  CHECK_FALSE(contains(g.model.calls[0].req.tools[0].input_schema_json, "pattern"));
}

TEST_CASE("marking: afresh no model sees the formulas that were there, the words stay (ADR 0097)") {
  Lib g;
  g.all();
  const auto said = g.start().mark_estimate({.afresh = true});
  REQUIRE(said);
  CHECK(contains(*said, "3 formulas that were there are dropped first"));
  CHECK(contains(*said, "3 parts"));
  CHECK(contains(g.card_of("fse"), "builds(table)"));  // only said
  g.formula({{"gives", {{{"claim", "keeps(order)"}, {"evidence", {"build_table"}}}}}});
  g.formula({{"gives", {{{"claim", "reports(frame, order)"}, {"evidence", {"read_frame"}}}}}});
  const auto text = g.marked({.afresh = true, .parts = 2});
  INFO(text);
  REQUIRE(g.model.calls.size() == 2);
  CHECK_FALSE(contains(g.sent(0), "its formula"));
  CHECK_FALSE(contains(g.sent(0), "decodes(frame)"));   // nor that of a user of it
  CHECK(contains(g.sent(0), "Write the formula of the part fse:fse"));
  CHECK(contains(g.sent(1), "G1 keeps(order)"));
  CHECK_FALSE(contains(g.card_of("fse"), "builds(table)"));
  CHECK(contains(g.card_of("read"), "read.G1 reports(frame, order)"));
  CHECK_FALSE(contains(g.card_of("app"), "need"));       // its turn did not come
  CHECK(contains(text, "left"));
  CHECK(contains(read(g.d / "words.ksl"), "type table"));
  // One part alone.
  g.model.calls.clear();
  g.table();
  (void)g.marked({.what = "fse:fse", .afresh = true});
  CHECK(contains(g.card_of("fse"), "fse.G1 builds(table)"));
  CHECK(contains(g.card_of("read"), "read.G1 reports(frame, order)"));
  CHECK_FALSE(g.start().mark_estimate({.what = "fse:nothing", .afresh = true}).has_value());
  // What chooses by the formulas that are there cannot go with it: they would be gone for nothing.
  for (const auto& o : {agents::MarkingOptions{.behind = true, .afresh = true}, agents::MarkingOptions{.afresh = true, .about = "table"}}) {
    const auto r = g.start().mark(o);
    REQUIRE_FALSE(r);
    CHECK(contains(r.error().message, "afresh"));
    CHECK(contains(g.card_of("fse"), "fse.G1 builds(table)"));
  }
}

TEST_CASE("marking: a job that ends by an exception leaves its place to the next one") {
  Lib g;
  g.cfg.max_parallel_agents = 1;
  agents::EngineOptions o;
  o.providers = g.model.factory();
  o.tests = &g.tests;
  const auto desk = agents::Desk::open(g.d.path(), g.cfg, o);
  REQUIRE(desk);
  std::atomic<int> done = 0;
  const auto all = [&] {
    agents::side_by_side(**desk, 3, [&](std::size_t i) {
      ++done;
      if (i == 0) throw std::runtime_error("the first");
    });
  };
  CHECK_THROWS_WITH(all(), "the first");
  CHECK(done == 3);
}
