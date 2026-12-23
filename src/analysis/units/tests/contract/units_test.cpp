#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/test/code_project.hpp"

using namespace kk;
using analysis::UnitGraph;
using test::CodeProject;

namespace {

// "a -> b, c": whom a unit of a block calls (or uses) by "block:name".
std::vector<std::string> to(const UnitGraph& g, std::string_view block, std::string_view name, bool call) {
  const auto u = g.find(block, name);
  std::string all;
  for (const auto& x : g.units) all += x.block + ":" + x.name + " ";
  REQUIRE_MESSAGE(u, std::string(name) << " among " << all);
  std::vector<std::string> out;
  for (const auto& e : g.out(*u)) {
    if (e.call == call) out.push_back(g.units[e.to].block + ":" + g.units[e.to].name);
  }
  return out;
}
std::vector<std::string> calls(const UnitGraph& g, std::string_view block, std::string_view name) { return to(g, block, name, true); }
std::vector<std::string> uses(const UnitGraph& g, std::string_view block, std::string_view name) { return to(g, block, name, false); }

const analysis::Unit& unit(const UnitGraph& g, std::string_view block, std::string_view name) {
  const auto u = g.find(block, name);
  REQUIRE_MESSAGE(u, std::string(name));
  return g.units[*u];
}

std::string card(const std::string& id, const std::string& lines = {}) { return "@block " + id + "\npurpose does " + id + "\nkind leaf\nthread any\n" + lines; }

using List = std::vector<std::string>;

CodeProject two_blocks() {
  return CodeProject({
      {"io/block.ksl", card("io", "fn open(path) -> File\nfn trim(s) -> string\n")},
      {"io/api/io.hpp", "#pragma once\n#include <string>\nclass File {\n public:\n  int read(int n = 1);\n  int find(int n) const;\n  bool ok() const { return fd_ >= 0; }\n private:\n  int fd_ = -1;\n};\n"
                        "File open(const std::string& path);\nstd::string trim(std::string s);\nstd::string trim(const char* s);\nenum Mode { kFast, kSafe };\n"},
      {"io/impl/io.cpp", "#include \"io.hpp\"\nnamespace {\nint limit() { return 3; }\nint check(int n) {\n  return n > limit() ? limit() : n;\n}\n}\n"
                         "int File::read(int n) { return check(n) + find(n); }\nint File::find(int n) const { return n; }\nFile open(const std::string& path) { return File(); }\n"
                         "std::string trim(std::string s) { return s; }\n"},
      {"io/impl/chars.cpp", "#include \"io.hpp\"\nstatic int check(int n) { return -n; }\nstd::string trim(const char* s) { return check(1) > 0 ? trim(std::string(s)) : \"\"; }\n"},
      {"app/block.ksl", card("app", "call io:open\n")},
      {"app/impl/app.cpp", "#include \"io.hpp\"\n#include <map>\nconstexpr int kLimit = 5;\nint run() {\n  File f = open(\"x\");\n  if (!f.ok()) return kLimit;\n  return f.read(kFast);\n}\n"
                           "int count(const std::map<int, int>& m) { return m.find(1) == m.end() ? 0 : 1; }\n"},
      {"other/block.ksl", card("other")},
      {"other/impl/other.cpp", "int open(const char* s);\nint go() { return open(\"x\"); }\nint limit() { return 9; }\n"},
  });
}

}  // namespace

TEST_CASE("units: a block falls into functions, types and constants, one unit for all overloads of a name") {
  const auto g = two_blocks().units();
  const auto [first, last] = g.of("io");
  List names;
  for (auto i = first; i < last; ++i) names.push_back(g.units[i].name);
  CHECK(names == List{"File", "File::find", "File::ok", "File::read", "Mode", "chars.cpp:check", "io.cpp:check", "limit", "open", "trim"});
  CHECK(unit(g, "io", "trim").at.size() == 4);  // two overloads, two prototypes
  CHECK_FALSE(unit(g, "io", "trim").at[0].prototype);
  CHECK(unit(g, "io", "trim").at[2].prototype);
  CHECK(unit(g, "io", "trim").exported);
  CHECK(unit(g, "io", "File::read").exported);
  CHECK_FALSE(unit(g, "io", "limit").exported);
  CHECK(unit(g, "io", "io.cpp:check").lines == 3);
  CHECK(unit(g, "io", "io.cpp:check").plain() == "check");
  CHECK(unit(g, "io", "File::read").owner() == "File");
  CHECK(unit(g, "io", "File").kind == "type");
  CHECK(unit(g, "app", "kLimit").kind == "data");
}

TEST_CASE("units: calls inside a block go to the file's own function first, to a method of the class, to an overload") {
  const auto g = two_blocks().units();
  CHECK(calls(g, "io", "io.cpp:check") == List{"io:limit"});
  CHECK(calls(g, "io", "File::read") == List{"io:File::find", "io:io.cpp:check"});
  CHECK(calls(g, "io", "trim") == List{"io:chars.cpp:check"});  // itself is no neighbour
  CHECK(uses(g, "io", "File::read") == List{"io:File"});
  CHECK(calls(g, "io", "open") == List{"io:File"});  // makes one
}

TEST_CASE("units: calls into a linked block, not into one without a link, not of a namesake of the standard library") {
  const auto g = two_blocks().units();
  CHECK(calls(g, "app", "run") == List{"io:File::ok", "io:File::read", "io:open"});
  CHECK(uses(g, "app", "run") == List{"app:kLimit", "io:File", "io:Mode"});  // kFast is a value of Mode
  CHECK(calls(g, "app", "count").empty());  // std::map::find, though File has a find
  CHECK(calls(g, "other", "go") == List{"other:open"});  // its own prototype; there is no link to io
}

TEST_CASE("units: a namespace in front of a call says whose function is meant, not the class or the file it stands in") {
  const auto g = CodeProject({
      {"work/block.ksl", card("work", "fn mark(n) -> int\nfn count(n) -> int\n")},
      {"work/api/work.hpp", "#pragma once\nnamespace lib::work {\nint mark(int n);\nint count(int n);\n}\n"},
      {"work/impl/work.cpp", "#include \"work.hpp\"\nnamespace lib::work {\nint mark(int n) { return n; }\nint count(int n) { return n; }\n}\n"},
      {"front/block.ksl", card("front", "call work:mark\ncall work:count\n")},
      {"front/api/front.hpp", "#pragma once\nnamespace lib {\nclass Front {\n public:\n  int mark(int n);\n  int count(int n);\n  int both(int n);\n  static int half(int n);\n  operator lib::Text() const;\n};\nclass LIB_API Big {\n public:\n  int pop();\n  static int make();\n};\n}\n"},
      {"front/impl/front.cpp", "#include \"front.hpp\"\n#include \"work.hpp\"\nnamespace lib {\nint Front::mark(int n) { return work::mark(n); }\n"
                               "int Front::count(int n) { return lib::work::count(n) + Front::half(n); }\nint Front::half(int n) { return n / 2; }\n"
                               "Front::operator lib::Text() const { return half(1); }\n"
                               "int Front::both(int n) { return mark(n) + count(n); }\n"
                               "int Big::pop() { return Big::make(); }\nint Big::make() { return 1; }\nint other() { return Big::make(); }\n}\n"},
      {"cli/block.ksl", card("cli", "call work:mark\n")},
      {"cli/impl/cli.cpp", "#include \"work.hpp\"\nnamespace lib::cli {\nnamespace {\nint mark(int n) { return work::mark(n); }\nint twice(int n) { return cli::mark(n) + mark(n); }\nint work(int n) { return work::count(n); }\n}\n"
                           "int run() { return twice(1); }\n}\n"},
      {"ring/block.ksl", card("ring")},
      {"ring/src/ring.rs", "pub struct Ring { n: i32 }\nimpl Ring {\n    pub fn pop(&self) -> i32 { Self::limit(self.n) }\n    fn limit(n: i32) -> i32 { n }\n}\n"
                           "pub fn mark(n: i32) -> i32 { slot::mark(n) }\n"},
      {"ring/src/slot.rs", "pub fn mark(n: i32) -> i32 { n }\n"},
  }).units();
  CHECK(calls(g, "front", "Front::mark") == List{"work:mark"});
  CHECK(calls(g, "front", "Front::count") == List{"front:Front::half", "work:count"});
  CHECK(calls(g, "front", "Front::both") == List{"front:Front::count", "front:Front::mark"});
  CHECK(calls(g, "cli", "mark") == List{"work:mark"});
  CHECK(calls(g, "cli", "twice") == List{"cli:mark"});
  CHECK(calls(g, "cli", "work") == List{"work:count"});  // the function has the name of the namespace
  CHECK(calls(g, "front", "Front::operator lib::Text") == List{"front:Front::half"});
  CHECK(unit(g, "front", "Front::operator lib::Text").owner() == "Front");
  for (const std::string from : {"Big::pop", "other"}) CHECK(calls(g, "front", from) == List{"front:Big::make"});  // the macro hides the class
  CHECK(calls(g, "ring", "Ring::pop") == List{"ring:Ring::limit"});  // Self is the class itself
  CHECK(calls(g, "ring", "ring.rs:mark") == List{"ring:slot.rs:mark"});
}

TEST_CASE("units: a class whose name begins like an operator owns its methods") {
  const auto g = CodeProject({{"a/block.ksl", card("a")},
                              {"a/api/a.hpp", "#pragma once\nclass operator_table {\n public:\n  int find(int n);\n  int twice(int n);\n  bool operator==(const operator_table& o) const;\n};\n"},
                              {"a/impl/a.cpp", "#include \"a.hpp\"\nint operator_table::find(int n) { return n; }\nint operator_table::twice(int n) { return find(n) * 2; }\n"
                                               "bool operator_table::operator==(const operator_table& o) const { return true; }\n"}})
                     .units();
  CHECK(unit(g, "a", "operator_table::twice").owner() == "operator_table");
  CHECK(unit(g, "a", "operator_table::operator==").owner() == "operator_table");
  CHECK(calls(g, "a", "operator_table::twice") == List{"a:operator_table::find"});
}

TEST_CASE("units: the hash follows the code of every definition, wherever it stands") {
  auto p = two_blocks();
  const auto before = p.units();
  p.edit("io/api/io.hpp", "int read(int n = 1)", "int read(int n = 2)");
  auto after = p.units();
  CHECK(unit(before, "io", "File::read").hash != unit(after, "io", "File::read").hash);
  CHECK(unit(before, "io", "File").hash == unit(after, "io", "File").hash);
  p.edit("io/api/io.hpp", "int read(int n = 2)", "int read(int n = 1)");
  p.edit("io/impl/io.cpp", "int File::find(int n) const { return n; }\n", "");
  p.set("io/impl/find.cpp", "#include \"io.hpp\"\n\n// Moved.\nint File::find(int n) const {\n  return n;\n}\n");
  after = p.units();
  CHECK(unit(before, "io", "File::find").hash == unit(after, "io", "File::find").hash);
  CHECK(unit(after, "io", "File::find").at[0].path == "blocks/io/impl/find.cpp");
}

TEST_CASE("units: a method only declared belongs to its class, a file keeps what is no definition") {
  CodeProject p({{"a/block.ksl", card("a")},
                 {"a/api/a.hpp", "#pragma once\nstruct ISource {\n  virtual ~ISource() = default;\n  virtual int next() = 0;\n};\nint sum(ISource& s);\nstatic_assert(sizeof(int) == 4);\n"},
                 {"a/impl/a.cpp", "#include \"a.hpp\"\nint sum(ISource& s) { return s.next(); }\n"}});
  const auto before = p.units();
  CHECK(calls(before, "a", "sum") == List{"a:ISource"});
  CHECK(unit(before, "a", "a.hpp").kind == "file");
  CHECK_FALSE(before.find("a", "ISource::next"));
  p.edit("a/api/a.hpp", "int next() = 0", "int next(int n) = 0");
  CHECK(unit(before, "a", "ISource").hash != unit(p.units(), "a", "ISource").hash);
}

TEST_CASE("units: Python modules, classes and what files share without a call") {
  CodeProject p({{"store/block.ksl", card("store", "fn save(x) -> none\n")},
                 {"store/store.py", "import os\n\nLIMIT = 3\n\nclass Ring:\n    def pop(self):\n        return self.size() - LIMIT\n\n    def size(self):\n        return 1\n\ndef save(x):\n    open(\"state/a.json\").write(x)\n"},
                 {"app/block.ksl", card("app", "call store:save\n")},
                 {"app/app.py", "import store\n\ndef main():\n    store.save(1)\n    r = store.Ring()\n    r.pop()\n    return open(\"state/a.json\"), os.environ[\"APP_MODE\"]\n"}},
                "@project toy\nlang python\n");
  const auto g = p.units();
  CHECK(calls(g, "store", "Ring.pop") == List{"store:Ring.size"});
  CHECK(calls(g, "app", "main") == List{"store:Ring", "store:Ring.pop", "store:save"});
  const auto shared = g.shared();
  REQUIRE(shared.contains("file:state/a.json"));
  CHECK(shared.at("file:state/a.json").size() == 2);
  CHECK_FALSE(shared.contains("env:APP_MODE"));  // nobody else names it
  CHECK(unit(g, "app", "main").flows == List{"env:APP_MODE", "file:state/a.json"});
}

TEST_CASE("units: a call on an object nobody can tell goes to the block the card names for it") {
  const auto graph = [](const std::string& link) {
    CodeProject p({{"stock/block.ksl", card("stock", "fn count(name) -> int\n")},
                   {"stock/stock.py", "class Stock:\n    def count(self, name):\n        return 1\n\n    def take(self, name):\n        return True\n"},
                   {"crate/block.ksl", card("crate", "fn take(name) -> bool\n")},
                   {"crate/crate.py", "class Crate:\n    def take(self, name):\n        return False\n"},
                   {"report/block.ksl", card("report", link)},
                   {"report/report.py", "def line(stock):\n    return stock.count(\"tea\")\n\ndef take(box):\n    return box.take(\"tea\")\n"}},
                  "@project toy\nlang python\n");
    return p.units();
  };
  // Every list has a count(), and two blocks have a take().
  CHECK(calls(graph("use stock\nuse crate\n"), "report", "line").empty());
  CHECK(calls(graph("use stock\nuse crate\n"), "report", "take").empty());
  const auto told = graph("call stock:count\ncall crate:take\nuse stock\n");
  CHECK(calls(told, "report", "line") == List{"stock:Stock.count"});
  CHECK(calls(told, "report", "take") == List{"crate:Crate.take"});
}

TEST_CASE("units: a function is made with types and constants, and with what the value of a constant calls") {
  const auto made = [](const UnitGraph& g, std::string_view block, std::string_view name) {
    const auto u = g.find(block, name);
    REQUIRE_MESSAGE(u, std::string(name));
    List out;
    for (const auto i : g.made_with(*u)) out.push_back(g.units[i].name);
    return out;
  };
  CodeProject cpp({{"tax/block.ksl", card("tax")},
                   {"tax/impl/tax.cpp", "constexpr int kRate = 20;\nconstexpr int half(int n) { return n / 2; }\nconstexpr int part(int n) { return half(n); }\nconstexpr int kAll = part(kRate) + 100;\n"
                                        "struct Step {\n  int by = 2;\n};\nstruct Sum {\n  Step step;\n};\nint twice(int n) { return 2 * n; }\nint total(int n) { return twice(n) * kAll; }\nint count(const Sum& s) { return s.step.by; }\n"}});
  const auto g = cpp.units();
  CHECK(made(g, "tax", "total") == List{"half", "kAll", "kRate", "part"});  // twice() is called
  CHECK(made(g, "tax", "count") == List{"Step", "Sum"});
  CHECK(made(g, "tax", "twice").empty());
  // Python keeps its constants in what is left of the file.
  CodeProject py({{"tax/block.ksl", card("tax")}, {"tax/tax.py", "RATE = 20\n\ndef total(n):\n    return n * RATE\n"}, {"tax/other.py", "WORD = 1\n"}}, "@project toy\nlang python\n");
  CHECK(made(py.units(), "tax", "total") == List{"tax.py"});
}

TEST_CASE("units: tests are no units, the same project gives the same graph") {
  auto p = two_blocks();
  p.set("io/tests/contract/io_test.cpp", "int helper() { return 1; }\n");
  const auto a = p.units(), b = p.units();
  CHECK_FALSE(a.find("io", "helper"));
  REQUIRE(a.units.size() == b.units.size());
  CHECK(a.edges == b.edges);
  const auto in = a.callers();
  const auto limit = a.find("io", "limit");
  REQUIRE(limit);
  CHECK(in[*limit].size() == 1);
}

TEST_CASE("units: the lines of a class are its own, without the methods written in it") {
  test::CodeProject p({{"io/block.ksl", card("io")},
                       {"io/impl/ring.cpp",
                        "class Ring {\n public:\n  int pop() {\n    --n;\n    return n;\n  }\n  struct Slot {\n    int v = 0;\n    int take() {\n      return v;\n    }\n  };\n  int n = 0;\n};\n"
                        "int alone() { return 1; }\n"}});
  const auto g = p.units();
  CHECK(unit(g, "io", "Ring::pop").lines == 4);
  CHECK(unit(g, "io", "Ring::Slot::take").lines == 3);
  CHECK(unit(g, "io", "Ring::Slot").lines == 3);
  CHECK(unit(g, "io", "Ring").lines == 4);
  CHECK(unit(g, "io", "alone").lines == 1);
}

TEST_CASE("units: a forward declaration in a source file changes nothing, one in a header is part of the function") {
  test::CodeProject p({{"io/block.ksl", card("io")}, {"io/api/io.hpp", "#pragma once\nint open(int n);\n"}, {"io/impl/io.cpp", "#include \"io.hpp\"\nint open(int n) { return n; }\nint inner(int n) { return n; }\n"}});
  const auto g = p.units();
  const auto open = unit(g, "io", "open").hash, inner = unit(g, "io", "inner").hash;
  p.set("io/impl/other.cpp", "int inner(int n);\nint open(int n);\n");
  auto h = p.units();
  CHECK(unit(h, "io", "open").hash == open);
  CHECK(unit(h, "io", "inner").hash == inner);
  CHECK(unit(h, "io", "inner").at.size() == 2);
  p.edit("io/api/io.hpp", "int open(int n);", "int open(int n = 3);");
  h = p.units();
  CHECK(unit(h, "io", "open").hash != open);
}
