// Tests as proofs of guarantees (docs/adr/0095): a model says which guarantees a test checks, the program looks at the lines it
// names; a tester who does not see the code writes tests for guarantees that have none.
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/proving_options.hpp"
#include "kk/analysis/units.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/text.hpp"
#include "kk/build/coverage.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/small_lib.hpp"

using namespace kk;
using namespace kk::test;
using base::contains;

namespace {

const std::string kTests = "tests/fse_test.cpp";

struct Proved : Lib {
  struct Ran {
    std::string name;
    std::vector<std::pair<std::string, std::string>> units;  // block, function
    std::vector<int> lines;                                  // of the file of the tests
    bool passed = true;
  };

  Proved() {
    write(d / kTests,
          "#include <doctest/doctest.h>\n"        // 1
          "#include \"fse.hpp\"\n"                // 2
          "TEST_CASE(\"the table is built\") {\n"  // 3
          "  const int t = build_table(2);\n"     // 4
          "  // CHECK the order too\n"            // 5
          "  CHECK(t == 4);\n"                    // 6
          "  if (t < 0) CHECK(t == 0);\n"         // 7
          "}\n"                                   // 8
          "TEST_CASE(\"a frame is read\") {\n"     // 9
          "  read_frame(1);\n"                    // 10
          "}\n");                                 // 11
    all();
  }
  static Ran table(bool passed = true) { return {"the table is built", {{"fse", "build_table"}, {"fse", "sort_table"}}, {3, 4, 6, 9}, passed}; }
  static Ran frame() { return {"a frame is read", {{"fse", "build_table"}, {"read", "read_frame"}}, {3, 9, 10}}; }

  // The map karkas spec tests leaves.
  void measured(const std::vector<Ran>& ran) const {
    const auto schema = project::load_schema(d.path());
    REQUIRE(schema);
    const auto graph = analysis::build_units(*schema, CodeProject::facts(*schema));
    build::TestMap map;
    for (const auto& t : ran) {
      build::TestFacts f;
      f.name = t.name;
      f.passed = t.passed;
      for (const auto& [block, unit] : t.units) {
        const auto u = graph.find(block, unit);
        REQUIRE(u);
        f.units.push_back({block, unit, 3, graph.units[*u].hash});
      }
      f.files.push_back({kTests, base::xxh3_hex(read(d / kTests)), t.lines});
      map.tests.push_back(std::move(f));
    }
    REQUIRE(build::save_tests(build::tests_file(d.path()), map));
  }
  void link(const std::string& claim, const std::vector<std::string>& asserts) { model.tool("links", {{"links", {{{"claim", claim}, {"asserts", asserts}}}}}); }
  void no_link() { model.tool("links", {{"links", json::array()}}); }
  std::string linked(const agents::ProvingOptions& o = {}) {
    auto r = start().link(o);
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    return *r;
  }
};

}  // namespace

TEST_CASE("proving: a model says which guarantees a test checks and by which lines (ADR 0095)") {
  Proved g;
  g.measured({Proved::table()});
  g.link("fse:fse.G1", {"tests/fse_test.cpp:6"});
  const auto text = g.linked();
  INFO(text);
  REQUIRE(g.model.calls.size() == 1);
  CHECK(g.model.calls[0].tier == "cheap");
  CHECK(contains(g.model.calls[0].req.meta_json, "linker"));
  const auto sent = g.sent(0);
  CHECK(contains(sent, "4   const int t = build_table(2);"));     // the test with its lines
  CHECK(contains(sent, "fse:fse.G1 builds(table)  in build_table"));
  CHECK_FALSE(contains(sent, "a frame is read"));                 // no other test
  CHECK_FALSE(contains(sent, "body_of_build"));                   // no code of the block
  CHECK(contains(g.card_of("fse"), "proof   fse.G1 \"the table is built\""));
  CHECK(contains(text, "fse:fse.G1  <- \"the table is built\"  tests/fse_test.cpp:6"));
  // It was asked about this test and these guarantees.
  g.model.calls.clear();
  CHECK(contains(g.linked(), "1 tests were asked about before"));
  CHECK(g.model.calls.empty());
  // Another guarantee of the code it runs: it is asked about again.
  g.formula({{"gives", {{{"claim", "builds(table)"}, {"evidence", {"build_table"}}}, {{"claim", "keeps(order)"}, {"evidence", {"sort_table"}}}}}});
  (void)g.marked({.what = "fse", .again = true});
  g.model.calls.clear();
  g.no_link();
  CHECK(contains(g.linked(), "1 tests check none of the guarantees"));
  CHECK(g.model.calls.size() == 1);
  CHECK(contains(g.sent(0), "fse:fse.G2 keeps(order)  in sort_table"));
}

TEST_CASE("proving: lines that are not there, did not run or check nothing are no proof") {
  Proved g;
  g.measured({Proved::table()});
  g.model.tool("links", {{"links", {{{"claim", "fse:fse.G7"}, {"asserts", {"6"}}}, {{"claim", "fse:fse.G1"}, {"asserts", {"tests/fse_test.cpp:10", "tests/fse_test.cpp:4-5", "7", "nowhere"}}}}}});
  g.link("fse:fse.G1", {});
  g.link("fse:fse.G1", {"4-6"});  // the file is the only one
  const auto text = g.linked();
  INFO(text);
  REQUIRE(g.model.calls.size() == 3);
  const auto wrong = g.sent(1);
  CHECK(contains(wrong, "'fse:fse.G7' is none of the guarantees"));
  CHECK(contains(wrong, "'tests/fse_test.cpp:10' are no lines of the test"));  // of another case
  CHECK(contains(wrong, "tests/fse_test.cpp:4-5 checks nothing"));             // a comment is no check
  CHECK(contains(wrong, "7 did not run"));
  CHECK(contains(wrong, "'nowhere' are no lines of the test"));
  CHECK(contains(g.sent(2), "name the lines that check it"));
  CHECK(contains(text, "tests/fse_test.cpp:4-6"));

  Proved never;
  never.measured({Proved::table()});
  for (int i = 0; i < 3; ++i) never.link("fse:fse.G1", {"99"});
  const auto none = never.linked();
  INFO(none);
  CHECK(contains(none, "no answer that could be taken"));
  CHECK_FALSE(contains(never.card_of("fse"), "proof"));
}

TEST_CASE("proving: a test that fails or ran other code is not asked about, one of several blocks sees what the outside sees") {
  Proved g;
  g.measured({Proved::table(false), Proved::frame()});
  g.no_link();
  const auto text = g.linked();
  INFO(text);
  REQUIRE(g.model.calls.size() == 1);
  CHECK(contains(text, "1 tests failed or ran other code"));
  const auto sent = g.sent(0);
  CHECK(contains(sent, "a frame is read"));
  CHECK(contains(sent, "read:read.G1 decodes(frame)"));

  auto code = read(g.d / "blocks/read/impl/read.cpp");
  write(g.d / "blocks/read/impl/read.cpp", base::replace_all(code, "build_table(n)", "build_table(n + 1)"));
  g.model.calls.clear();
  CHECK(contains(g.linked({.again = true}), "2 tests failed or ran other code"));
  CHECK(g.model.calls.empty());
  // Without a map there is nothing to say.
  std::filesystem::remove(build::tests_file(g.d.path()));
  const auto none = g.start().link({});
  REQUIRE_FALSE(none);
  CHECK(contains(none.error().message, "karkas spec tests"));
}

TEST_CASE("proving: the price is told before anything is asked, the budget stops it between two tests") {
  Proved g;
  g.measured({Proved::table(), Proved::frame()});
  const auto said = g.start().link_estimate({});
  REQUIRE(said);
  INFO(*said);
  CHECK(contains(*said, "2 tests, one answer each"));
  CHECK(contains(*said, "tokens in"));
  CHECK(g.model.calls.empty());
  CHECK_FALSE(contains(g.card_of("fse"), "proof"));
  CHECK(contains(*g.start().link_estimate({.what = "fse"}), "1 tests, one answer each"));  // the other one belongs to the project
  CHECK_FALSE(g.start().link_estimate({.what = "nobody"}));

  g.cfg.spec.budget_tokens = 100;  // an answer of the script is 100 tokens in and 20 out
  g.cfg.max_parallel_agents = 1;
  g.link("fse:fse.G1", {"tests/fse_test.cpp:6"});
  const auto text = g.linked();
  INFO(text);
  CHECK(g.model.calls.size() == 1);
  CHECK(std::stod(said->substr(said->find("\n  ~") + 4)) == doctest::Approx(static_cast<double>(g.weight(0))).epsilon(0.03));  // with the description of the tool
  CHECK(contains(text, "1 tests are left"));
  CHECK(contains(text, "budget"));
}

TEST_CASE("proving: a tester writes tests for guarantees that have none, from the guarantee and not from the code") {
  Proved g;
  g.model.tool("write_file", {{"path", "tests/contract/fse_test.cpp"}, {"content", "TEST_CASE(\"fse.G1 the table is built\") { CHECK(build_table(2) == 4); }\n"}});
  g.model.tool("report", {{"status", "done"}, {"fix", "one test"}});
  const auto text = g.start().prove("fse");
  REQUIRE_MESSAGE(text, (text ? "" : text.error().str()));
  INFO(*text);
  REQUIRE(g.model.calls.size() == 2);
  const auto sent = g.sent(0);
  CHECK(contains(sent, "You are the TESTER"));
  CHECK(contains(sent, "fse.G1 builds(table)  by int build_table(int n)"));
  CHECK(contains(sent, "begins with the identifier"));
  CHECK(contains(sent, "builds(out)"));  // what the predicate means
  CHECK_FALSE(contains(sent, "body_of_build"));
  CHECK(contains(*text, "guarantees of fse without a test: fse.G1"));
  CHECK(contains(*text, "karkas spec tests"));
  CHECK_FALSE(std::filesystem::exists(g.d / ".karkas/tickets/T-0001.ksl"));
  CHECK_FALSE(contains(g.card_of("fse"), "proof"));  // the run of the test links it

  // What has a test is not written again; a block without a formula has nothing to test.
  auto card = g.card_of("fse");
  write(g.d / "blocks/fse/block.ksl", card + "proof   fse.G1 \"fse.G1 the table is built\"\n");
  g.model.calls.clear();
  CHECK(contains(*g.start().prove("fse"), "has a test"));
  CHECK_FALSE(g.start().prove("app"));
  CHECK_FALSE(g.start().prove("nobody"));
  CHECK(g.model.calls.empty());
}

TEST_CASE("proving: a test of a guarantee that fails on the code as it is becomes one bug for the human") {
  Proved g;
  auto run = [&] {
    g.model.tool("write_file", {{"path", "tests/contract/fse_test.cpp"}, {"content", "TEST_CASE(\"fse.G1 the table is built\") { CHECK(build_table(2) == 5); }\n"}});
    g.model.tool("report", {{"status", "done"}, {"cause", "fse.G1 fails"}});
    const auto text = g.start().prove("fse");
    REQUIRE_MESSAGE(text, (text ? "" : text.error().str()));
    return *text;
  };
  g.tests.fn = [](const std::vector<std::string>&) {
    build::TestRun r;
    r.build_ok = true;
    r.text = "fse: 1 failed\n";
    build::BlockTests b;
    b.block = "fse";
    b.failures = {"contract: fse.G1 the table is built (fse_test.cpp:1)"};
    r.blocks.push_back(b);
    return r;
  };
  const auto text = run();
  INFO(text);
  CHECK(contains(text, "fse.G1 fails on the code as it is -> T-0001"));
  const auto ticket = g.ticket();
  CHECK(contains(ticket, "kind    bug"));
  CHECK(contains(ticket, "fse:fse.G1 builds(table)"));
  CHECK(contains(ticket, "the table is built (fse_test.cpp:1)"));
  CHECK(contains(run(), "T-0001"));
  CHECK_FALSE(std::filesystem::exists(g.d / ".karkas/tickets/T-0002.ksl"));
}

TEST_CASE("proving: tests that did not end are no bug of a guarantee (ADR 0100)") {
  Proved g;
  g.model.tool("write_file", {{"path", "tests/contract/fse_test.cpp"}, {"content", "TEST_CASE(\"fse.G1 the table is built\") { while (true) {} }\n"}});
  g.model.tool("report", {{"status", "done"}});
  g.tests.fn = [](const std::vector<std::string>&) {
    build::TestRun r;
    r.build_ok = true;
    r.text = "build ok; tests (ctest): NOT FINISHED: it wrote nothing for 600 s\nfse.G1 starts\n";
    r.cut = "it wrote nothing for 600 s";
    return r;
  };
  const auto text = g.start().prove("fse");
  REQUIRE_MESSAGE(text, (text ? "" : text.error().str()));
  INFO(*text);
  CHECK(contains(*text, "whether the new tests pass is not known"));
  CHECK(contains(*text, "it wrote nothing for 600 s"));
  CHECK_FALSE(contains(*text, "fails on the code as it is"));
  CHECK_FALSE(std::filesystem::exists(g.d / ".karkas/tickets/T-0001.ksl"));
}

TEST_CASE("proving: the tester of an imported block sees what it shows, not its code") {
  Setup g;
  write(g.d / "project.ksl", "@project old\nlang cpp\n");
  write(g.d / "words.ksl", words_ksl("type table\n"));
  write(g.d / "lib/fse.hpp", "#pragma once\nint build_table(int n);\n");
  write(g.d / "lib/fse.cpp", "#include \"fse.hpp\"\nint build_table(int n) {\n  int body_of_build = 2 * n;\n  return body_of_build;\n}\n");
  g.card("fse", "kind leaf\nthread any\nfiles lib/fse.hpp lib/fse.cpp\npart fse\ngive fse.G1 builds(table) ev=build_table\n");
  g.cfg.test_dir = "tests";
  write(g.d / "tests/old_test.cpp", "// an old test\n");
  g.model.tool("read_file", {{"path", "lib/fse.cpp"}});
  g.model.tool("write_file", {{"path", "tests/fse_g1.cpp"}, {"content", "// fse.G1 the table is built\nint main() {}\n"}});
  g.model.tool("report", {{"status", "done"}, {"files", "tests/fse_g1.cpp"}});
  const auto text = g.start().prove("fse");
  REQUIRE_MESSAGE(text, (text ? "" : text.error().str()));
  INFO(*text);
  const auto sent = g.sent(0);
  CHECK(contains(sent, "TESTER of the guarantees"));
  CHECK(contains(sent, "int build_table(int n);"));
  CHECK(contains(sent, "an old test"));
  CHECK_FALSE(contains(sent, "body_of_build"));
  const auto& answer = g.model.calls.at(1).req.messages.back().content;
  REQUIRE_FALSE(answer.empty());
  CHECK(answer.back().is_error);
  CHECK(contains(answer.back().text, "written from the guarantee"));
  CHECK_FALSE(contains(*text, "still without"));
}
