// Which test runs what (docs/adr/0095): where it belongs, which tests a change asks for, which parts failing tests point at.
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/text.hpp"
#include "kk/build/coverage.hpp"
#include "kk/build/rig.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/scripted_rig.hpp"

using namespace kk;
using namespace kk::build;
using base::contains;

namespace {

// Three blocks, two of them in a group; text is shared by all.
struct Three {
  test::CodeProject project{{{"lib/block.ksl", "@block lib\npurpose the library\nkind    group\n"},
                             {"lib/ring/block.ksl", "@block lib.ring\npurpose rings\nkind    leaf\nthread  any\nfn      push(n) -> int\nuse     text\npart    put ring.cpp ring.hpp\npart    take take.cpp\n"},
                             {"lib/ring/api/ring.hpp", "#pragma once\nint push(int n);\nint pop(int n);\n"},
                             {"lib/ring/impl/ring.cpp", "#include \"ring.hpp\"\nint slot(int n) {\n  n += 1;\n  n += 2;\n  n += 3;\n  return n;\n}\nint push(int n) {\n  return slot(n);\n}\n"},
                             {"lib/ring/impl/take.cpp", "#include \"ring.hpp\"\nint pop(int n) {\n  n -= 1;\n  n -= 2;\n  return n;\n}\n"},
                             {"lib/file/block.ksl", "@block lib.file\npurpose files\nkind    leaf\nthread  any\nfn      load(n) -> int\n"},
                             {"lib/file/api/file.hpp", "#pragma once\nint load(int n);\n"},
                             {"lib/file/impl/file.cpp", "#include \"file.hpp\"\nint load(int n) {\n  n *= 2;\n  n *= 3;\n  return n;\n}\n"},
                             {"text/block.ksl", "@block text\npurpose words\nkind    shared\nthread  any\nfn      width(n) -> int\n"},
                             {"text/api/text.hpp", "#pragma once\nint width(int n);\n"},
                             {"text/impl/text.cpp", "#include \"text.hpp\"\nint width(int n) {\n  n += 7;\n  n += 8;\n  return n;\n}\n"},
                             {"app/block.ksl", "@block app\npurpose the program\nkind    leaf\nthread  any\nfn      go(n) -> int\n"},
                             {"app/api/app.hpp", "#pragma once\nint go(int n);\n"},
                             {"app/impl/app.cpp", "#include \"app.hpp\"\nint go(int n) {\n  n += 1;\n  n += 2;\n  return n;\n}\n"}}};
  project::Schema schema = project.schema();
  analysis::UnitGraph graph = project.units();
};

const std::string kRing = "blocks/lib/ring/impl/ring.cpp", kTake = "blocks/lib/ring/impl/take.cpp", kFile = "blocks/lib/file/impl/file.cpp", kText = "blocks/text/impl/text.cpp",
                  kApp = "blocks/app/impl/app.cpp";

TestRan ran(RanLines lines, bool passed = true) {
  TestRan r;
  r.passed = passed;
  r.lines = std::move(lines);
  return r;
}

const RanLines kPush = {{kRing, {2, 3, 4, 5, 6, 7, 8, 9, 10}}}, kPop = {{kTake, {2, 3, 4, 5, 6}}}, kLoad = {{kFile, {2, 3, 4, 5, 6}}}, kWidth = {{kText, {2, 3, 4, 5, 6}}}, kGo = {{kApp, {2, 3, 4, 5, 6}}};

RanLines both(RanLines a, const RanLines& b) {
  for (const auto& [f, l] : b) a[f].insert(a[f].end(), l.begin(), l.end());
  return a;
}

struct Scripted : test::ScriptedRig {
  Scripted(const Three& t, Tests all) : ScriptedRig(t.project.path(), std::move(all)) {}
  Scripted(const std::filesystem::path& tree, Tests all) : ScriptedRig(tree, std::move(all)) {}
};

std::vector<std::pair<std::string, TestRan>> six() {
  return {{"push", ran(kPush)}, {"pop", ran(kPop, false)}, {"round", ran(both(kPush, kPop), false)}, {"load", ran(both(kLoad, kWidth))}, {"both", ran(both(kPush, both(kLoad, kWidth)))}, {"go", ran(both(kGo, kPush))}};
}

TestMap measured(const Three& t, std::vector<std::pair<std::string, TestRan>> all = six()) {
  Scripted rig(t, std::move(all));
  auto m = measure_tests(rig, t.graph, {});
  REQUIRE_MESSAGE(m, (m ? "" : m.error().str()));
  return *m;
}

std::string home(const Three& t, const TestMap& m, const std::string& test) {
  const auto* x = m.find(test);
  REQUIRE(x != nullptr);
  return home_of(t.schema, *x, 3);
}

std::vector<std::pair<std::string, TestRan>> passing() {
  auto all = six();
  std::erase_if(all, [](const auto& x) { return !x.second.passed; });
  return all;  // push, load, both, go
}

std::vector<std::string> now_outdated(const Three& t, const TestMap& m) { return outdated(m, t.project.units(), t.project.path()); }

}  // namespace

TEST_CASE("coverage: a test belongs to the smallest block that holds what it runs") {
  const Three t;
  const auto m = measured(t);
  REQUIRE(m.tests.size() == 6);
  CHECK(home(t, m, "push") == "lib.ring");
  CHECK(home(t, m, "pop") == "lib.ring");
  CHECK(home(t, m, "load") == "lib.file");  // what everybody uses does not pull it up
  CHECK(home(t, m, "both") == "lib");
  CHECK(home(t, m, "go").empty());          // two blocks with nothing above them: the project
  const auto only = measured(t, {{"width", ran(kWidth)}, {"touch", ran({{kFile, {2, 3, 4, 5, 6}}, {kApp, {2, 3}}})}, {"none", ran({})}});
  CHECK(home(t, only, "width") == "text");
  CHECK(home(t, only, "touch") == "lib.file");  // two lines of app are too few to count
  CHECK(home(t, only, "none").empty());
}

TEST_CASE("coverage: a test runs functions, each with the lines it ran") {
  const Three t;
  const auto m = measured(t);
  const auto* push = m.find("push");
  REQUIRE(push->units.size() == 2);
  CHECK(push->units[0].unit == "push");
  CHECK(push->units[0].lines == 3);
  CHECK(push->units[1].unit == "slot");
  CHECK(push->units[1].lines == 6);
  CHECK(push->passed);
  CHECK_FALSE(m.find("pop")->passed);
}

TEST_CASE("coverage: a test that failed is asked again, one whose code stayed is not") {
  const Three t;
  CHECK(now_outdated(t, measured(t)) == std::vector<std::string>{"pop", "round"});
  CHECK(now_outdated(t, measured(t, passing())).empty());
}

TEST_CASE("coverage: after a change the tests that ran the changed code are asked again") {
  Three t;
  const auto m = measured(t, passing());
  t.project.edit("lib/file/impl/file.cpp", "n *= 3;", "n *= 4;");
  t.project.edit("app/impl/app.cpp", "  n += 1;\n", "  n += 1;  // the first\n");  // a comment
  CHECK(now_outdated(t, m) == std::vector<std::string>{"load", "both"});
  t.project.edit("lib/ring/impl/ring.cpp", "slot(int n)", "place(int n)");
  t.project.edit("lib/ring/impl/ring.cpp", "slot(n)", "place(n)");
  CHECK(now_outdated(t, m).size() == 4);  // a function that is gone
}

TEST_CASE("coverage: a test is asked again when a constant or a type of what it ran is another one") {
  const std::string file = "blocks/tax/impl/tax.cpp";
  test::CodeProject p({{"tax/block.ksl", "@block tax\npurpose taxes\nkind    leaf\nthread  any\nfn      total(n) -> int\nfn      count(n) -> int\n"},
                       {"tax/api/tax.hpp", "#pragma once\nint total(int n);\nint count(int n);\n"},
                       {"tax/impl/tax.cpp", "#include \"tax.hpp\"\nconstexpr int kRate = 20;\nconstexpr int kAll = kRate + 100;\nstruct Step {\n  int by = 2;\n};\nint total(int n) {\n  n *= kAll;\n  return n;\n}\nint count(int n) {\n  Step s;\n  return n * s.by;\n}\n"}});
  Scripted rig(p.path(), {{"total", ran({{file, {7, 8, 9, 10}}})}, {"count", ran({{file, {5, 11, 12, 13, 14}}})}, {"head", ran({{file, {7}}})}});
  const auto m = measure_tests(rig, p.units(), {});
  REQUIRE(m);
  auto old = [&] { return outdated(*m, p.units(), p.path()); };
  CHECK(old().empty());
  REQUIRE(m->find("count")->units.size() == 1);  // the type is no function
  CHECK(m->find("head")->units.size() == 1);     // a compiled function has no line that runs without it
  p.edit("tax/impl/tax.cpp", "kRate = 20", "kRate = 21");
  CHECK(old() == std::vector<std::string>{"total", "head"});
  p.edit("tax/impl/tax.cpp", "kRate = 21", "kRate = 20");
  p.edit("tax/impl/tax.cpp", "int by = 2", "int by = 3");
  CHECK(old() == std::vector<std::string>{"count"});
}

TEST_CASE("coverage: a function that is only defined when its file is loaded did not run") {
  const std::string rates = "blocks/rates/rates.py", shop = "blocks/shop/shop.py";
  test::CodeProject p({{"rates/block.ksl", "@block rates\npurpose the rates\nkind    leaf\nthread  any\nfn      never(n) -> int\n"},
                       {"rates/rates.py", "RATE = 20\nNAMES = []\n\n@cached\ndef never(\n    n,\n):\n    return n\n"},
                       {"shop/block.ksl", "@block shop\npurpose the shop\nkind    leaf\nthread  any\nfn      total(n) -> int\nuse     rates\n"},
                       {"shop/shop.py", "import rates\n\ndef total(n):\n    return n * rates.RATE\n\nclass Box:\n    size = 3\n    def open(self):\n        self.n = 1\n\ndef short(n): return n\n"}},
                      "@project toy\nlang python\n");
  Scripted rig(p.path(), {{"total", ran({{rates, {1, 2, 4, 5}}, {shop, {1, 3, 4, 6, 7, 8, 11}}})}});
  const auto m = measure_tests(rig, p.units(), {});
  REQUIRE(m);
  const auto* total = m->find("total");
  std::string units;
  for (const auto& c : total->units) units += c.block + ":" + c.unit + " " + std::to_string(c.lines) + ", ";
  CHECK(units == "shop:short 1, shop:total 2, ");  // of a function in one line nothing says that it was only defined
  CHECK(home_of(p.schema(), *total, 2) == "shop");
  auto old_after = [&](const std::string& path, const std::string& from, const std::string& to) {
    p.edit(path, from, to);
    const auto n = outdated(*m, p.units(), p.path()).size();
    p.edit(path, to, from);
    return n == 1;
  };
  CHECK(outdated(*m, p.units(), p.path()).empty());
  CHECK(old_after("rates/rates.py", "RATE = 20", "RATE = 21"));
  CHECK(old_after("shop/shop.py", "size = 3", "size = 4"));
  CHECK_FALSE(old_after("rates/rates.py", "return n", "return n + 1"));
  CHECK_FALSE(old_after("shop/shop.py", "self.n = 1", "self.n = 2"));
  // Kept in the file of the map too.
  const auto file = p.path() / "map.json";
  REQUIRE(save_tests(file, *m));
  const auto back = load_tests(file);
  REQUIRE(back);
  CHECK(back->find("total")->loaded == total->loaded);
  CHECK(outdated(*back, p.units(), p.path()).empty());
  p.edit("rates/rates.py", "RATE = 20", "RATE = 21");
  CHECK(outdated(*back, p.units(), p.path()).size() == 1);
}

TEST_CASE("coverage: a test whose own file changed is asked again") {
  Three t;
  t.project.set("lib/ring/tests/contract/ring_test.cpp", "TEST_CASE(\"push\") { CHECK(push(1) == 7); }\n");
  const auto m = measured(t, {{"push", ran(both(kPush, {{"blocks/lib/ring/tests/contract/ring_test.cpp", {1}}}))}, {"load", ran(kLoad)}});
  CHECK(now_outdated(t, m).empty());
  t.project.edit("lib/ring/tests/contract/ring_test.cpp", "== 7", "== 8");
  CHECK(now_outdated(t, m) == std::vector<std::string>{"push"});
}

TEST_CASE("coverage: a test that is a script is asked again when the script changed") {
  Three t;
  t.project.set("lib/ring/tests/help.sh", "app --help | grep -q usage\n");
  const std::string script = "blocks/lib/ring/tests/help.sh";
  Scripted rig(t, {{"help", ran(kPush)}});
  rig.scripts["help"] = {script, kRing};  // what a block owns is code, no test
  const auto m = measure_tests(rig, t.graph, {});
  REQUIRE(m);
  REQUIRE(m->tests[0].files.size() == 1);
  CHECK(m->tests[0].files[0].path == script);
  CHECK(m->tests[0].files[0].lines.empty());
  CHECK(now_outdated(t, *m).empty());
  const auto code = code_of(m->tests[0], t.project.path());
  REQUIRE(code.size() == 1);
  CHECK(code[0].from == 1);
  CHECK(code[0].to == 1);
  CHECK(code[0].text == "1 app --help | grep -q usage\n");
  t.project.edit("lib/ring/tests/help.sh", "usage", "Usage");
  CHECK(now_outdated(t, *m) == std::vector<std::string>{"help"});
}

TEST_CASE("coverage: the code of a test is the case it is and what it calls in the files of the tests") {
  Three t;
  const std::string file = "blocks/lib/ring/tests/contract/ring_test.cpp";
  t.project.set("lib/ring/tests/contract/ring_test.cpp",
                "#include <doctest/doctest.h>\n"            // 1
                "\n"                                        // 2
                "namespace {\n"                             // 3
                "int twice(int n) {\n"                      // 4
                "  return 2 * n;\n"                         // 5
                "}\n"                                       // 6
                "int never(int n) {\n"                      // 7
                "  return n;\n"                             // 8
                "}\n"                                       // 9
                "}  // namespace\n"                         // 10
                "\n"                                        // 11
                "TEST_CASE(\"push adds\") {\n"              // 12
                "  CHECK(push(1) == twice(1));\n"           // 13
                "}\n"                                       // 14
                "TEST_CASE(\"pop takes\") {\n"              // 15
                "  CHECK(pop(1) == 0);\n"                   // 16
                "}\n"                                       // 17
                "TEST_CASE(\"short\") { CHECK(pop(2) == 1); }\n");  // 18
  // Every case of a program says its name when it starts: line 12, 15 and 18 ran in each test.
  const auto m = measured(t, {{"lib.ring/contract: push adds", ran({{file, {4, 5, 12, 13, 15, 18}}})}, {"lib.ring/contract: short", ran({{file, {12, 15, 18}}})}});
  auto where = [&](std::size_t test) {
    std::string out;
    for (const auto& c : code_of(m.tests[test], t.project.path())) out += std::to_string(c.from) + "-" + std::to_string(c.to) + " ";
    return out;
  };
  CHECK(where(0) == "4-6 12-14 ");
  CHECK(where(1) == "18-18 ");
  CHECK(contains(code_of(m.tests[0], t.project.path())[1].text, "13   CHECK(push(1) == twice(1));\n"));
}

TEST_CASE("coverage: of a long class only the methods that ran are its test") {
  Three t;
  std::string text = "import unittest\nclass TestRing(unittest.TestCase):\n";
  for (int i = 0; i < 60; ++i) text += "    def test_" + std::to_string(i) + "(self):\n        self.assertEqual(" + std::to_string(i) + ", 1)\n\n";
  const std::string file = "blocks/lib/ring/tests/test_ring.py";
  t.project.set("lib/ring/tests/test_ring.py", text);
  const auto m = measured(t, {{"test_ring.TestRing.test_1", ran({{file, {1, 2, 3, 6, 7, 9}}})}});  // the heads run when the class is made
  const auto code = code_of(m.tests[0], t.project.path());
  REQUIRE(code.size() == 2);
  CHECK(code[0].from == 2);
  CHECK(code[0].to == 2);
  CHECK(code[1].from == 6);
  CHECK(code[1].to == 7);
}

TEST_CASE("coverage: a test that says in its name which guarantee it checks is its proof") {
  Three t;
  t.project.edit("lib/ring/block.ksl", "part    take take.cpp\n", "part    take take.cpp\ngive    put.G1 stores(items) ev=push\ngive    put.G2 stores(items) @full ev=slot\ngive    take.G1 reads(items) ev=pop\n");
  const auto schema = t.project.schema();
  const auto graph = t.project.units();
  const auto a = guarantees::assemble(schema, graph);
  const auto m = measured(t, {{"lib.ring/contract: put.G1 what is put stays", ran(kPush)},
                              {"put.G2, put.G1: twice", ran(kPush)},
                              {"lib.ring:take.G1 takes", ran(kPop)},
                              {"take.G1 fails", ran(kPop, false)},
                              {"take.G1 does not run it", ran(kPush)},
                              {"put.G7 is none", ran(kPush)},
                              {"output.G1 is another word", ran(kPush)}});
  const auto p = proofs_by_name(m, a);
  std::string said;
  for (const auto& x : p) said += x.ref + " <- " + x.test + "\n";
  CHECK(contains(to_text(m, a, 3), "3 guarantees: 0 with a test, 0 trusted by it"));
  CHECK(said == "lib.ring:put.G1 <- lib.ring/contract: put.G1 what is put stays\nlib.ring:put.G2 <- put.G2, put.G1: twice\nlib.ring:put.G1 <- put.G2, put.G1: twice\n"
                "lib.ring:take.G1 <- lib.ring:take.G1 takes\n");

  // Where the name of a test is a name of the language.
  const auto n = measured(t, {{"tests/test_ring.py::PutTest::test_put_G1_what_is_put_stays", ran(kPush)},
                              {"tests/test_ring.py::test_put_g2", ran(kPush)},
                              {"test_take_G1_takes", ran(kPop)},
                              {"tests/test_put_G1.py::test_other", ran(kPush)},  // a file proves nothing
                              {"test_put_G1x", ran(kPush)},
                              {"test_output_G1", ran(kPush)}});
  said.clear();
  for (const auto& x : proofs_by_name(n, a)) said += x.ref + " <- " + x.test + "\n";
  CHECK(said == "lib.ring:put.G1 <- tests/test_ring.py::PutTest::test_put_G1_what_is_put_stays\nlib.ring:put.G2 <- tests/test_ring.py::test_put_g2\nlib.ring:take.G1 <- test_take_G1_takes\n");
}

TEST_CASE("coverage: a proof whose test is gone is told") {
  Three t;
  t.project.edit("lib/ring/block.ksl", "part    take take.cpp\n", "part    take take.cpp\ngive    put.G1 stores(items) ev=push\nproof   put.G1 \"push\"\nproof   put.G1 \"push it\"\n");
  const auto schema = t.project.schema();
  const auto graph = t.project.units();
  const auto lost = lost_proofs({"push", "pop"}, guarantees::assemble(schema, graph));
  REQUIRE(lost.size() == 1);
  CHECK(lost[0].ref == "lib.ring:put.G1");
  CHECK(lost[0].test == "push it");
}

TEST_CASE("coverage: a guarantee whose evidence is a type or a constant is checked by the tests of the functions that name it") {
  const std::string file = "blocks/ring/impl/ring.cpp";
  test::CodeProject p({{"ring/block.ksl", "@block ring\npurpose rings\nkind    leaf\nthread  any\nfn      room() -> int\npart    ring ring.cpp ring.hpp\n"
                                          "give    ring.G1 stores(items) ev=Ring\ngive    ring.G2 keeps(items) ev=kRoom\n"},
                       {"ring/api/ring.hpp", "#pragma once\nint room();\n"},
                       {"ring/impl/ring.cpp", "#include \"ring.hpp\"\nconstexpr int kRoom = 8;\nstruct Ring {\n  int n = 0;\n  int size() const {\n    return n;\n  }\n};\nint room() {\n  return kRoom;\n}\nint alone() {\n  return 1;\n}\n"}});
  const auto schema = p.schema();
  const auto graph = p.units();
  const auto a = guarantees::assemble(schema, graph);
  Scripted rig(p.path(), {{"ring.G1 of its method", ran({{file, {5, 6}}})}, {"ring.G1 of another", ran({{file, {9, 10}}})}, {"ring.G2 of who names it", ran({{file, {9, 10}}})}, {"ring.G2 of nobody", ran({{file, {12, 13}}})}});
  const auto m = measure_tests(rig, graph, {});
  REQUIRE(m);
  std::string said;
  for (const auto& x : proofs_by_name(*m, a)) said += x.test + "\n";
  CHECK(said == "ring.G1 of its method\nring.G2 of who names it\n");
}

TEST_CASE("coverage: tests that are trusted vouch for a guarantee whose code changed") {
  Three t;
  t.project.edit("lib/ring/block.ksl", "part    put ring.cpp ring.hpp\npart    take take.cpp\n",
                 "part    put code=0000000000000001 ring.cpp ring.hpp\npart    take code=0000000000000001 take.cpp\ngive    put.G1 stores(items) src=test ev=push at=0000000000000001 kill=0.80\ngive    put.G2 stores(items) @full ev=slot at=0000000000000001\n"
                 "give    take.G1 reads(items) src=test ev=pop at=0000000000000001 kill=0.80\ngive    take.G2 keeps(items) src=test ev=pop at=0000000000000001 kill=0.80\n"
                 "give    take.G3 reads(items) @full src=test ev=pop,peek at=0000000000000001 kill=0.80\nproof   take.G3 \"pop\"\n"
                 "give    take.G4 keeps(items) @full src=test ev=pop at=0000000000000001\nproof   take.G4 \"pop\"\n"
                 "proof   put.G1 \"push\"\nproof   put.G2 \"push\"\nproof   take.G1 \"pop\"\nproof   take.G2 \"push\"\n");
  const auto schema = t.project.schema();
  const auto graph = t.project.units();
  const auto a = guarantees::assemble(schema, graph);
  // put.G2 is not trusted by its test, the test of take.G2 does not run what the guarantee speaks of, take.G3 names a function
  // that is gone, nobody looked whether the test of take.G4 notices mistakes in the code it was confirmed for last.
  CHECK(vouched_for(measured(t, {{"push", ran(kPush)}, {"pop", ran(kPop)}}), a, t.project.path()) == std::vector<std::string>{"lib.ring:put.G1", "lib.ring:take.G1"});
  CHECK(contains(to_text(measured(t, {{"push", ran(kPush)}}), a, 3), "6 guarantees: 6 with a test, 5 trusted by it"));
  CHECK(vouched_for(measured(t, {{"push", ran(kPush)}, {"pop", ran(kPop, false)}}), a, t.project.path()) == std::vector<std::string>{"lib.ring:put.G1"});
  CHECK(vouched_for(measured(t, {{"pop", ran(kPop)}}), a, t.project.path()) == std::vector<std::string>{"lib.ring:take.G1"});
  // Measured for other code: it says nothing of the code as it is now.
  const auto old = measured(t, {{"push", ran(kPush)}, {"pop", ran(kPop)}});
  t.project.edit("lib/ring/impl/take.cpp", "n -= 2", "n -= 3");
  const auto later = t.project.units();
  const auto b = guarantees::assemble(schema, later);
  CHECK(vouched_for(old, b, t.project.path()) == std::vector<std::string>{"lib.ring:put.G1"});
}

TEST_CASE("coverage: measured again, only what changed runs, and new tests") {
  Three t;
  auto all = passing();
  const auto m = measured(t, all);
  t.project.edit("lib/file/impl/file.cpp", "n *= 3;", "n *= 4;");
  all.erase(all.begin());  // push is gone
  all.emplace_back("fresh", ran(kPop));
  Scripted rig(t, all);
  MeasureOptions o;
  o.before = &m;
  int told = 0;
  o.on_progress = [&](std::size_t done, std::size_t of, const std::function<TestMap()>& so_far) {
    ++told;
    CHECK(of == 3);
    CHECK(so_far().tests.size() == 1 + done);  // go is still known
  };
  const auto again = measure_tests(rig, t.project.units(), o);
  REQUIRE(again);
  CHECK(rig.asked == std::vector<std::string>{"load", "both", "fresh"});
  CHECK(told == 3);
  CHECK(again->find("push") == nullptr);
  CHECK(again->find("go") != nullptr);
  CHECK(now_outdated(t, *again).empty());
}

TEST_CASE("coverage: a build that fails is told, the tests are not run") {
  const Three t;
  Scripted rig(t, six());
  rig.builds_well = false;
  const auto m = measure_tests(rig, t.graph, {});
  REQUIRE_FALSE(m);
  CHECK(contains(m.error().message, "a.cpp:1: error: no"));
  CHECK(rig.asked.empty());
}

TEST_CASE("coverage: a part that a test of a guarantee runs and nothing leads to is a hidden link") {
  Three t;
  const std::string file = "blocks/lib/ring/tests/ring_test.cpp";
  t.project.set("lib/ring/tests/ring_test.cpp", "TEST_CASE(\"push\") { CHECK(push(1) == width(7)); }\nTEST_CASE(\"other\") { load(1); }\n");
  const std::string ring = "part    take take.cpp\n", give = ring + "give    put.G1 stores(items) ev=push\nproof   put.G1 \"push\"\n";
  t.project.edit("lib/ring/block.ksl", ring, give);
  const auto runs = [&](RanLines lines, bool passed = true) {
    lines[file] = {1};
    return ran(std::move(lines), passed);
  };
  auto hidden = [&](std::vector<std::pair<std::string, TestRan>> all, int lines = 3) {
    const auto schema = t.project.schema();
    const auto graph = t.project.units();
    const auto a = guarantees::assemble(schema, graph);
    Scripted rig(t, std::move(all));
    const auto m = measure_tests(rig, graph, {});
    REQUIRE(m);
    std::string out;
    for (const auto& h : hidden_links(*m, a, t.project.path(), lines)) out += h.ref + " -> " + h.part + " (" + base::join(h.tests, ", ") + ")\n";
    return out;
  };
  // The test names push and width; go of the program and load of the files run without a word of either.
  const auto all = both(kPush, both(kWidth, both(kGo, kLoad)));
  CHECK(hidden({{"push", runs(all)}, {"load", ran(kLoad)}, {"pop", ran(kPop)}}) == "lib.ring:put.G1 -> app (push)\nlib.ring:put.G1 -> lib.file (push)\n");
  CHECK(hidden({{"push", runs(all)}, {"load", ran(kLoad)}, {"pop", ran(kPop)}}, 9).empty());                       // too few of their lines
  CHECK(hidden({{"push", runs(all, false)}, {"load", ran(kLoad)}, {"pop", ran(kPop)}}).empty());                   // a test that fails proves nothing
  CHECK(hidden({{"push", runs(all)}, {"load", ran(both(kGo, kLoad))}, {"pop", ran(both(kPop, both(kGo, kLoad)))}}).empty());  // what every test runs is the start of the program
  // The formula names it, or the code leads there.
  t.project.edit("lib/ring/block.ksl", give, give + "need    put.A1 reads(items) by=lib.file\n");
  CHECK(hidden({{"push", runs(all)}, {"load", ran(kLoad)}, {"pop", ran(kPop)}}) == "lib.ring:put.G1 -> app (push)\n");
  t.project.edit("lib/ring/block.ksl", "use     text\n", "use     text\ncall    app:go\n");
  t.project.edit("lib/ring/impl/ring.cpp", "return slot(n);", "return slot(go(n));");
  CHECK(hidden({{"push", runs(all)}, {"load", ran(kLoad)}, {"pop", ran(kPop)}}).empty());
  // A program that runs whole leads to all of its parts.
  t.project.edit("lib/ring/impl/ring.cpp", "return slot(go(n));", "return slot(n);");
  t.project.edit("app/block.ksl", "kind    leaf", "kind    entry");
  CHECK(hidden({{"push", runs(all)}, {"load", ran(kLoad)}, {"pop", ran(kPop)}}).empty());
}

TEST_CASE("coverage: hidden links are told in a few lines") {
  CHECK(to_text(std::vector<HiddenLink>{}).empty());
  std::vector<HiddenLink> links = {{"lib.ring:put.G1", "app", {"push", "round", "both", "go"}}};
  CHECK(to_text(links) == "hidden links? a test of the guarantee runs the part, and nothing it calls, needs or the test names leads there\n  lib.ring:put.G1 -> app: push, round, both and 1 more\n");
  for (int i = 0; i < 30; ++i) links.push_back({"lib.ring:put.G2", "app", {"push"}});
  CHECK(contains(to_text(links), "\n  ... 11 more\n"));
}

TEST_CASE("coverage: parts that failing tests run are suspected, those that passing tests run too less") {
  const Three t;
  const auto a = guarantees::assemble(t.schema, t.graph);
  const auto s = suspects(measured(t), a);
  REQUIRE(s.size() >= 2);
  // take: 2 of 2 failing tests, no passing one: 2/sqrt(2*2)
  CHECK(s[0].part == "lib.ring:take");
  CHECK(s[0].score == doctest::Approx(1.0));
  CHECK(s[0].failed == 2);
  CHECK(s[0].passed == 0);
  CHECK(s[0].units == std::vector<std::string>{"pop"});
  // put: 1 of 2 failing, 3 passing (push, both, go): 1/sqrt(2*4)
  CHECK(s[1].part == "lib.ring:put");
  CHECK(s[1].score == doctest::Approx(0.35355).epsilon(0.001));
  CHECK(s.size() == 2);  // what no failing test runs is not suspected
  CHECK(suspects(measured(t, {{"push", ran(kPush)}}), a).empty());
}

TEST_CASE("coverage: the list of suspects names a few functions of a part, not all") {
  CHECK(contains(to_text({{"lib.ring:put", 1.0, 2, 0, {"a", "b", "c", "d", "e"}}}, 5), "1.00  lib.ring:put  2 failing, 0 passing: a, b, c, d, e\n"));
  const std::vector<Suspect> two = {{"lib.ring:put", 0.5, 1, 3, {"a", "b", "c", "d", "e", "f", "g"}}, {"lib.file", 0.1, 1, 9, {"load"}}};
  CHECK(contains(to_text(two, 1), "0.50  lib.ring:put  1 failing, 3 passing: a, b, c, d, e, ...\n... 1 more\n"));
}

TEST_CASE("coverage: kept in a file and read again") {
  Three t;
  t.project.set("lib/ring/tests/a.cpp", "a\nb\nc\nd\n");
  auto all = six();
  all[1].second.lines["blocks/lib/ring/tests/a.cpp"] = {1, 2, 4};
  auto m = measured(t, all);
  m.tests[0].asked = "77";
  const auto file = t.project.path() / "map.json";
  REQUIRE(save_tests(file, m));
  const auto back = load_tests(file);
  REQUIRE(back);
  REQUIRE(back->tests.size() == 6);
  CHECK(back->find("pop")->units == m.find("pop")->units);
  CHECK(back->find("pop")->files == m.find("pop")->files);
  CHECK(back->find("pop")->files[0].lines == std::vector<int>{1, 2, 4});
  CHECK(back->find("push")->asked == "77");
  CHECK_FALSE(back->find("pop")->passed);
  CHECK(now_outdated(t, *back) == now_outdated(t, m));
  const auto none = load_tests(t.project.path() / "none.json");
  REQUIRE(none);
  CHECK(none->tests.empty());
  test::write(file, "{ no json");
  CHECK_FALSE(load_tests(file));
  test::write(file, R"js({"schema": "karkas.tests/1", "tests": [1, "push", {"name": "odd", "passed": "yes", "units": {"a": 1}, "files": 3}, {"name": "pop", "passed": false}]})js");
  const auto odd = load_tests(file);
  REQUIRE(odd);
  REQUIRE(odd->tests.size() == 2);
  CHECK(odd->find("odd")->units.empty());
  CHECK_FALSE(odd->find("odd")->passed);  // it does not say so
  CHECK_FALSE(odd->find("pop")->passed);
}

TEST_CASE("coverage: told in a few lines") {
  const Three t;
  const auto a = guarantees::assemble(t.schema, t.graph);
  const auto text = to_text(measured(t), a, 3);
  INFO(text);
  CHECK(contains(text, "6 tests, 2 fail"));
  CHECK(contains(text, "lib.ring 3"));  // push, pop, round belong to it
  CHECK_FALSE(contains(text, "no test runs"));
  const auto less = to_text(measured(t, {{"push", ran(kPush)}}), a, 3);
  INFO(less);
  CHECK(contains(less, "no test runs: app, lib.file, lib.ring:take, text"));
}
