// From the words of a request to the parts of the project (docs/adr/0095): a model says the request in the words of the
// dictionary, the program searches; parts without a formula get one on the way; a model reads the first ones.
#include <string>
#include <vector>

#include "kk/agents/finding_options.hpp"
#include "kk/agents/marking_options.hpp"
#include "kk/base/text.hpp"
#include "kk/test/small_lib.hpp"

using namespace kk;
using namespace kk::test;
using base::contains;

namespace {

struct Asked : Lib {
  void request(const std::string& claim, const std::string& kind = "repair") {
    model.tool("request", {{"kind", kind}, {"need", {{{"claim", claim}}}}, {"confidence", "high"}});
  }
  std::string found(agents::FindingOptions o) {
    auto r = start().find(o);
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    return *r;
  }
};

json cause(const std::string& part, const std::string& file, int from, int to) {
  return {{"ranking", {{{"part", part}, {"file", file}, {"from", from}, {"to", to}, {"reason", "it doubles"}, {"confidence", "high"}}}}};
}

}  // namespace

TEST_CASE("finding: the request in the words of the project, then the search of the program (ADR 0095)") {
  Asked g;
  g.all();
  g.request("builds(table)");
  const auto text = g.found({.text = "the table of symbols comes out wrong", .bug = true});
  INFO(text);
  REQUIRE(g.model.calls.size() == 1);
  CHECK(g.model.calls[0].tier == "cheap");
  CHECK(contains(g.model.calls[0].req.meta_json, "translator"));
  const auto sent = g.sent(0);
  CHECK(contains(sent, "the table of symbols comes out wrong"));
  CHECK(contains(sent, "builds(out)"));           // the predicates
  CHECK(contains(sent, "colour"));                // every word there is
  CHECK_FALSE(contains(sent, "body_of_build"));   // no code
  CHECK_FALSE(contains(sent, "fse"));             // no card and no name of a block
  CHECK(contains(text, "repair | need: builds(table)"));
  CHECK(contains(text, "fse:fse"));
  CHECK(contains(text, "exact"));
}

TEST_CASE("finding: a formula with an unknown word or without a need goes back, after two repeats there is none") {
  Asked g;
  g.all();
  g.request("builds(tabel)");
  g.model.tool("request", {{"kind", "add"}, {"need", json::array()}});
  g.request("builds(table)");
  CHECK(contains(g.found({.text = "x"}), "fse:fse"));
  REQUIRE(g.model.calls.size() == 3);
  CHECK(contains(g.sent(1), "'tabel'"));
  CHECK(contains(g.sent(2), "need is empty"));

  Asked h;
  h.all();
  for (int i = 0; i < 3; ++i) h.request("builds(tabel)");
  const auto r = h.start().find({.text = "x"});
  REQUIRE_FALSE(r);
  CHECK(contains(r.error().message, "'tabel'"));
}

TEST_CASE("finding: a request that is said in claims needs no model, a wrong one is an error") {
  Asked g;
  g.all();
  CHECK(contains(g.found({.formula = "change: decodes(frame)"}), "read:read"));
  CHECK(g.model.calls.empty());
  CHECK_FALSE(g.start().find({.formula = "change: decodes(framme)"}));
  CHECK_FALSE(g.start().find({}));
}

TEST_CASE("finding: when no guarantee answers, the parts whose code speaks of it get their formula and are searched again") {
  Asked g;
  g.cfg.spec.fog = 1;
  g.frame();
  (void)g.marked({.what = "read"});
  g.model.calls.clear();
  g.request("builds(table)");
  g.table();
  const auto text = g.found({.text = "sort_table doubles the numbers", .bug = true});
  INFO(text);
  REQUIRE(g.model.calls.size() == 2);
  CHECK(contains(g.model.calls[1].req.meta_json, "marker"));
  CHECK(contains(g.sent(1), "Write the formula of the part fse:fse"));
  CHECK(contains(g.card_of("fse"), "fse.G1 builds(table)"));
  CHECK_FALSE(contains(g.card_of("app"), "need"));
  CHECK(contains(text, "fse:fse"));
  CHECK(contains(text, "exact"));
  CHECK(contains(text, "got a formula on the way: fse:fse"));
}

TEST_CASE("finding: without the permission to write formulas the parts whose code speaks of it are named") {
  Asked g;
  g.frame();
  (void)g.marked({.what = "read"});
  g.model.calls.clear();
  g.request("builds(table)");
  const auto text = g.found({.text = "sort_table doubles the numbers", .mark = false});
  INFO(text);
  CHECK(g.model.calls.size() == 1);
  CHECK(contains(text, "no formula yet, their code speaks of it: fse:fse"));
  CHECK_FALSE(contains(g.card_of("fse"), "give"));
}

TEST_CASE("finding: a model reads the parts of a bug that were found and names lines of them, no others") {
  Asked g;
  g.all();
  g.request("builds(table)");
  g.model.tool("cause", cause("app:app", "blocks/app/impl/main.cpp", 2, 2));
  g.model.tool("cause", cause("fse:fse", "blocks/fse/impl/fse.cpp", 40, 50));
  g.model.tool("cause", cause("fse:fse", "blocks/fse/impl/fse.cpp", 2, 2));
  const auto text = g.found({.text = "twice as large", .bug = true, .localize = true});
  INFO(text);
  REQUIRE(g.model.calls.size() == 4);
  CHECK(contains(g.model.calls[1].req.meta_json, "localizer"));
  CHECK(contains(g.sent(1), "int body_of_build"));
  CHECK(contains(g.sent(1), "twice as large"));
  CHECK_FALSE(contains(g.sent(1), "secret_of_read"));  // not among the found ones
  CHECK(contains(g.sent(2), "app:app"));
  CHECK(contains(g.sent(3), "40"));
  CHECK(contains(text, "blocks/fse/impl/fse.cpp:2 (high) it doubles"));

  Asked h;  // what is to be added has no cause to look for
  h.all();
  h.request("builds(table)", "add");
  (void)h.found({.text = "a table more", .localize = true});
  CHECK(h.model.calls.size() == 1);
}

TEST_CASE("finding: a ticket starts with the answer of the search, its formula stays in the ticket and the worker hears of its parts") {
  Asked g;
  g.all();
  g.request("builds(table)");
  g.model.tool("dispatch", dispatch("fse"));
  g.model.tool("edit_file", {{"path", "impl/fse.cpp"}, {"old", "n * 2"}, {"new", "n * 1"}});
  auto said = report("fixed");
  said["formula"] = {{{"part", "fse"}, {"holds", {"G1"}}}};
  g.model.tool("report", said);
  const auto r = g.start().debug("the table is twice as large", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  INFO(*r);
  REQUIRE(g.model.calls.size() >= 4);
  CHECK(contains(g.model.calls[0].req.meta_json, "translator"));
  const auto orchestrator = g.sent(1);
  CHECK(contains(orchestrator, "what the guarantees of the parts answer"));
  CHECK(contains(orchestrator, "repair | need: builds(table)"));
  CHECK(contains(orchestrator, "fse:fse"));
  const auto worker = g.sent(2);
  CHECK(contains(worker, "The search by guarantees puts these parts of your block first"));
  CHECK(contains(worker, "fse:fse builds(table)"));
  CHECK(contains(g.ticket(), "repair: builds(table)"));
}

TEST_CASE("finding: a ticket that runs again takes the formula it has, a new message is translated again") {
  Asked g;
  g.all();
  auto escalate = [&] { g.model.tool("escalate", {{"note", "a human decides"}}); };
  g.request("builds(table)");
  escalate();
  REQUIRE(g.start().debug("the table is twice as large", {}));
  g.model.calls.clear();
  escalate();
  REQUIRE(g.start().run_ticket("T-0001", true));
  REQUIRE(g.model.calls.size() == 1);
  CHECK(contains(g.sent(0), "repair | need: builds(table)"));
  g.model.calls.clear();
  g.request("keeps(order)");
  escalate();
  REQUIRE(g.start().run_ticket("T-0001", true, "no, the order is wrong"));
  REQUIRE(g.model.calls.size() == 2);
  CHECK(contains(g.sent(0), "no, the order is wrong"));
  CHECK(contains(g.sent(1), "need: keeps(order)"));
}

TEST_CASE("finding: a ticket does without it when few parts have a formula, when it is switched off, when the model fails") {
  auto first = [](Asked& g) {
    g.model.tool("escalate", {{"note", "a human decides"}});
    REQUIRE(g.start().debug("sort_table doubles the numbers", {}));
    return g.sent(g.model.calls.size() - 1);
  };
  Asked few;
  few.frame();
  (void)few.marked({.what = "read"});
  few.model.calls.clear();
  CHECK_FALSE(contains(first(few), "what the guarantees"));
  CHECK(few.model.calls.size() == 1);

  Asked off;
  off.all();
  off.cfg.spec.find = false;
  CHECK_FALSE(contains(first(off), "what the guarantees"));
  CHECK(off.model.calls.size() == 1);

  Asked fails;
  fails.all();
  for (int i = 0; i < 3; ++i) fails.request("builds(tabel)");
  const auto sent = first(fails);
  CHECK_FALSE(contains(sent, "what the guarantees"));
  CHECK(contains(sent, "the code index finds"));  // the words of the ticket, as before
}

TEST_CASE("finding: the parts nearest to a text get their formula") {
  Asked g;
  g.table();
  const auto text = g.marked({.about = "who sorts the table", .parts = 1});
  INFO(text);
  CHECK(g.model.calls.size() == 1);
  CHECK(contains(text, "fse:fse  +G1"));
  CHECK_FALSE(contains(text, "left"));
}

TEST_CASE("finding: for a bug the parts the failing tests run are named, by the tests that were measured last") {
  auto measured = [](Asked& g) {
    write(g.d / ".karkas/cache/evidence/tests.json",
          R"js({"schema": "karkas.tests/1", "tests": [
            {"name": "halves", "passed": false, "units": [["read", "read_frame", 3, "h"]], "files": []},
            {"name": "builds", "passed": true, "units": [["fse", "build_table", 3, "h"]], "files": []}]})js");
  };
  Asked g;
  g.all();
  measured(g);
  g.request("builds(table)");
  const auto text = g.found({.text = "twice as large", .bug = true});
  INFO(text);
  CHECK(contains(text, "the failing tests run these parts"));
  CHECK(contains(text, "read:read 1.00"));
  CHECK_FALSE(contains(text, "fse:fse 0"));  // no failing test runs it

  Asked h;  // nothing is wrong, something is missing
  h.all();
  measured(h);
  h.request("builds(table)", "add");
  CHECK_FALSE(contains(h.found({.text = "a table more"}), "failing tests"));
}
