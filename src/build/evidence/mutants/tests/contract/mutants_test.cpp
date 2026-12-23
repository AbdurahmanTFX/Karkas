// Small wrong changes of the code (docs/adr/0095): a test that passes with one of them does not check what the code promises.
#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/build/mutants.hpp"
#include "kk/build/rig.hpp"
#include "kk/project/lang.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using namespace kk::build;
using base::contains;

namespace fs = std::filesystem;

namespace {

// Every changed text, one a line, "kind: line".
std::vector<std::string> changes(const char* lang, const std::string& text, std::vector<int> lines = {}) {
  if (lines.empty()) {
    for (int i = 1; i <= static_cast<int>(std::ranges::count(text, '\n')) + 1; ++i) lines.push_back(i);
  }
  std::vector<std::string> out;
  for (const auto& m : mutations_of(*project::language_by_id(lang), text, lines)) {
    const auto all = base::split(mutated(text, m), '\n', false);
    REQUIRE(m.line >= 1);
    REQUIRE(static_cast<std::size_t>(m.line) <= all.size());
    out.push_back(m.kind + ": " + std::string(base::trim(all[static_cast<std::size_t>(m.line) - 1])));
  }
  return out;
}

bool has(const std::vector<std::string>& all, const std::string& one) { return std::ranges::find(all, one) != all.end(); }

}  // namespace

TEST_CASE("mutants: comparisons, bounds, calls, constants, conditions and arguments of C++") {
  const auto all = changes("cpp",
                           "int sum(const int* a, int n) {\n"
                           "  int s = 0;\n"
                           "  for (int i = 0; i < n; ++i) s += a[i];\n"
                           "  if (s == 10) reset(n, s);\n"
                           "  check(n);\n"
                           "  return s;\n"
                           "}\n");
  CAPTURE(base::join(all, "\n"));
  CHECK(has(all, "constant: int s = 1;"));
  CHECK(has(all, "constant: for (int i = 1; i < n; ++i) s += a[i];"));
  CHECK(has(all, "compare: for (int i = 0; i <= n; ++i) s += a[i];"));
  CHECK(has(all, "bound: for (int i = 0; i < n - 1; ++i) s += a[i];"));
  CHECK(has(all, "compare: if (s != 10) reset(n, s);"));
  CHECK(has(all, "constant: if (s == 11) reset(n, s);"));
  CHECK(has(all, "condition: if (!(s == 10)) reset(n, s);"));
  CHECK(has(all, "arguments: if (s == 10) reset(s, n);"));
  CHECK(has(all, "arithmetic: for (int i = 0; i < n; ++i) s -= a[i];"));
  CHECK(has(all, "call: {}"));  // check(n);
  CHECK(has(all, "answer: return {};"));
  CHECK(all.size() == 11);
}

TEST_CASE("mutants: what is added and multiplied, and and or") {
  const auto all = changes("cpp", "  f.left *= gain_;\n  s += a * b - c / d;\n  if (a && b || c) go();\n  char c = '*';\n  *p = -x;\n  int* q = &y;\n");
  CAPTURE(base::join(all, "\n"));
  CHECK(has(all, "arithmetic: f.left /= gain_;"));
  CHECK(has(all, "arithmetic: s -= a * b - c / d;"));
  CHECK(has(all, "arithmetic: s += a / b - c / d;"));
  CHECK(has(all, "arithmetic: s += a * b + c / d;"));
  CHECK(has(all, "arithmetic: s += a * b - c * d;"));
  CHECK(has(all, "logic: if (a || b || c) go();"));
  CHECK(has(all, "logic: if (a && b && c) go();"));
  CHECK(has(all, "condition: if (!(a && b || c)) go();"));
  CHECK(std::ranges::count(all, std::string("assignment: {}")) == 3);  // f.left, s, *p
  CHECK(all.size() == 11);
  const auto py = changes("python", "if a and b or c:\n    s = s + x\n");
  CAPTURE(base::join(py, "\n"));
  CHECK(has(py, "logic: if a or b or c:"));
  CHECK(has(py, "logic: if a and b and c:"));
  CHECK(has(py, "arithmetic: s = s - x"));
}

TEST_CASE("mutants: a statement that does not happen, also one of several in a line") {
  const auto all = changes("cpp", "  void set(float g) override { gain_ = g; notify(); }\n  m.at(k)[2] = f(\n      1);\n  this->n_ |= 4;\n  bool same = a == b;\n  if (x) y = 2;\n");
  CAPTURE(base::join(all, "\n"));
  CHECK(has(all, "assignment: void set(float g) override { {} notify(); }"));
  CHECK(has(all, "call: void set(float g) override { gain_ = g; {} }"));
  CHECK(std::ranges::count(all, std::string("assignment: {}")) == 2);  // over two lines, and |=
  CHECK_FALSE(has(all, "assignment: if (x) {}"));
  const auto py = changes("python", "def f(self):\n    n = 0\n    self.n = n\n");
  CAPTURE(base::join(py, "\n"));
  CHECK(std::ranges::count(py, std::string("assignment: pass")) == 1);  // without the first n nothing would run at all
}

TEST_CASE("mutants: what is no code, or says nothing when it changes, is left alone") {
  CHECK(changes("cpp", "// if (a == 1) b(c, d);\nconst char* s = \"x == 0\";  // 7\n").empty());
  CHECK(changes("cpp", "#include \"a1.hpp\"\n#define N 4\n").empty());
  CHECK(changes("cpp", "std::vector<int> v = f<A, B>(x);\ntemplate <class T>\nauto g() -> int;\n").empty());
  CHECK(changes("cpp", "  assert(n > 0);\n  static_assert(sizeof(int) == 4);\n").empty());
  CHECK(changes("cpp", "  int a1 = f(b2, 0x1F, 1.5);\n").empty());  // names, hexadecimal and broken numbers
  const auto declares = changes("cpp", "  if (auto x = find(k)) return x;\n");
  CHECK(declares == std::vector<std::string>{"answer: if (auto x = find(k)) return {};"});  // !(auto x = ...) is no code
  const auto first = changes("cpp", "  if (const auto r = read(k); !r.ok) return r;\n");
  REQUIRE(first.size() == 2);
  CHECK(first[0] == "condition: if (const auto r = read(k); !(!r.ok)) return r;");
}

TEST_CASE("mutants: only in the lines that are asked for") {
  const std::string text = "int f(int n) {\n  if (n > 3) return 0;\n  return n + 1;\n}\n";
  const auto all = changes("cpp", text, {3});
  CHECK(all == std::vector<std::string>{"answer: return {};", "arithmetic: return n - 1;", "constant: return n + 0;"});
}

TEST_CASE("mutants: a call over several lines, a condition with brackets inside") {
  const auto all = changes("cpp", "void f() {\n  store(name,\n        value(2));\n  if (ready(x) && (a || b)) go();\n}\n");
  CAPTURE(base::join(all, "\n"));
  CHECK(has(all, "condition: if (!(ready(x) && (a || b))) go();"));
  const auto m = mutations_of(*project::language_by_id("cpp"), "void f() {\n  store(name,\n        value(2));\n}\n", {2});
  REQUIRE(m.size() == 1);
  CHECK(m[0].kind == "call");
  CHECK(mutated("void f() {\n  store(name,\n        value(2));\n}\n", m[0]) == "void f() {\n  {}\n}\n");
}

TEST_CASE("mutants: Python, Go and JavaScript") {
  const auto py = changes("python", "def total(items):\n    n = 0\n    for i in range(len(items)):\n        if items[i] >= 5 and True:\n            add(items, n)\n    return n\n");
  CAPTURE(base::join(py, "\n"));
  CHECK(has(py, "constant: n = 1"));
  CHECK(has(py, "bound: for i in range(len(items) - 1):"));
  CHECK(has(py, "compare: if items[i] > 5 and True:"));
  CHECK(has(py, "condition: if not (items[i] >= 5 and True):"));
  CHECK(has(py, "constant: if items[i] >= 5 and False:"));
  CHECK(has(py, "arguments: add(n, items)"));
  CHECK(has(py, "call: pass"));
  const auto go = changes("go", "func f(n int) int {\n\tif n < 2 {\n\t\tstep(n)\n\t}\n\tif x := g(n); x != nil {\n\t\treturn 1\n\t}\n}\n");
  CAPTURE(base::join(go, "\n"));
  CHECK(has(go, "condition: if !(n < 2) {"));
  CHECK(has(go, "compare: if n <= 2 {"));
  CHECK(has(go, "compare: if x := g(n); x == nil {"));
  CHECK(has(go, "call: "));  // the line is empty
  const auto js = changes("javascript", "function f(a, b) {\n  if (a === b) go(a, b);\n  return a ? 1 : 0;\n}\n");
  CHECK(has(js, "compare: if (a !== b) go(a, b);"));
  CHECK_FALSE(has(js, "arguments: function f(b, a) {"));
}

TEST_CASE("mutants: where the order says nothing nobody can notice another one") {
  auto swaps = [](const char* lang, const std::string& line) {
    return std::ranges::count_if(changes(lang, line + "\n"), [](const std::string& x) { return x.starts_with("arguments: "); });
  };
  CHECK(swaps("python", "x = cut(size, limit)") == 1);
  CHECK(swaps("python", "x = min(size, limit)") == 0);
  CHECK(swaps("python", "x = math.gcd(size, limit)") == 0);
  CHECK(swaps("python", "with contextlib.suppress(OSError, ValueError):") == 0);
  CHECK(swaps("javascript", "const x = Math.max(size, limit);") == 0);
  CHECK(swaps("javascript", "const x = Math.pow(size, limit);") == 1);
  CHECK(swaps("cpp", "const auto x = std::min(size, limit);") == 0);
  CHECK(swaps("cpp", "const auto x = std::max<int>(size, limit);") == 0);
}

TEST_CASE("mutants: what is JavaScript stays JavaScript") {
  const auto fields = changes("javascript", "class A {\n  n = 0;\n  * each (f) {\n    f.x = a ? b\n      : c\n    f.y = 1;\n  }\n}\n");
  CAPTURE(base::join(fields, "\n"));
  CHECK(fields == std::vector<std::string>{"assignment: ;", "constant: n = 1;", "assignment: ;", "condition: f.x = a ? c", "assignment: ;", "constant: f.y = 0;"});
  const std::string text = "const it = { return: stop };\nconst {\n  a = o.a,\n  b = o.b,\n} = o;\nreturn `one\n  two`;\n";
  std::vector<std::string> all;
  for (const auto& m : mutations_of(*project::language_by_id("javascript"), text, {1, 2, 3, 4, 5, 6, 7})) all.push_back(mutated(text, m));
  CHECK(all == std::vector<std::string>{"const it = { return: stop };\nconst {\n  a = o.a,\n  b = o.b,\n} = o;\nreturn undefined;\n"});
}

TEST_CASE("mutants: a negation left out, the answers of a choice in the place of each other, an empty answer") {
  const auto all = changes("cpp",
                           "  keep(!seen && ready);\n"
                           "  if (!open) go();\n"
                           "  if (!open && x) go();\n"
                           "  return full ? first : last;\n"
                           "  auto x = a ? b(c ? d : e) : f;\n"
                           "  x = y != z;\n"
                           "  if (bad) return fail(k);\n"
                           "  return {};\n"
                           "  return nullptr;\n"
                           "  return std::nullopt;\n"
                           "  return;\n");
  CAPTURE(base::join(all, "\n"));
  CHECK(has(all, "logic: keep(seen && ready);"));
  CHECK_FALSE(has(all, "logic: if (open) go();"));  // the same as !(!open)
  CHECK(has(all, "condition: if (!(!open)) go();"));
  CHECK(has(all, "logic: if (open && x) go();"));
  CHECK(has(all, "condition: return full ? last : first;"));
  CHECK(has(all, "answer: return {};"));
  CHECK(has(all, "condition: auto x = a ? f : b(c ? d : e);"));
  CHECK(has(all, "condition: auto x = a ? b(c ? e : d) : f;"));
  CHECK(has(all, "answer: if (bad) return {};"));
  CHECK(std::ranges::count_if(all, [](const std::string& m) { return m.starts_with("answer: "); }) == 2);  // what is empty stays empty
  CHECK(std::ranges::count_if(all, [](const std::string& m) { return m.starts_with("logic: "); }) == 4);
  const auto js = changes("javascript", "const count = (a) => a ?? b?.c;\nconst s = done ? 'x' : ' '\nreturn [...all].filter((x) => !x.done)\n  .map(one)\nreturn undefined\n");
  CAPTURE(base::join(js, "\n"));
  CHECK(has(js, "condition: const s = done ? ' ' : 'x'"));
  CHECK(has(js, "logic: return [...all].filter((x) => x.done)"));
  CHECK(has(js, "answer: return undefined"));
  CHECK(js.size() == 3);
}

TEST_CASE("mutants: choices and filters of Python inside of a line") {
  const auto all = changes("python",
                           "size = small if n < 3 else big\n"
                           "names = {k: v for k, v in all if v if k}\n"
                           "return not done\n"
                           "if x not in y and z is not None:\n"
                           "    return None\n"
                           "@cache(1)\n"
                           "ok = a and not b\n"
                           "same = (not\n"
                           "        any(a))\n"
                           "x.doc = \\\n"
                           "    \"\"\"one\n"
                           "    two\"\"\"\n");
  CAPTURE(base::join(all, "\n"));
  CHECK(has(all, "condition: size = small if not (n < 3) else big"));
  CHECK(has(all, "condition: names = {k: v for k, v in all if not (v) if k}"));
  CHECK(has(all, "condition: names = {k: v for k, v in all if v if not (k)}"));
  CHECK(has(all, "logic: return done"));
  CHECK(has(all, "answer: return None"));
  CHECK(has(all, "condition: if not (x not in y and z is not None):"));
  CHECK(has(all, "logic: ok = a and b"));
  CHECK(std::ranges::count_if(all, [](const std::string& m) { return m.starts_with("answer: "); }) == 1);
  CHECK_FALSE(has(all, "call: pass"));  // neither a decorator nor the rest of a line
  CHECK(std::ranges::count_if(all, [](const std::string& m) { return m.starts_with("logic: "); }) == 5);
  CHECK(has(all, "assignment: pass"));
  const std::string text = "def f():\n    x.doc = \\\n    \"\"\"one\n    two\"\"\"\n    return \"\"\"three\n    \"\"\"\n";
  std::vector<std::string> long_ones;
  for (const auto& m : mutations_of(*project::language_by_id("python"), text, {2, 5})) long_ones.push_back(mutated(text, m));
  CHECK(long_ones == std::vector<std::string>{"def f():\n    pass\n    return \"\"\"three\n    \"\"\"\n", "def f():\n    x.doc = \\\n    \"\"\"one\n    two\"\"\"\n    return None\n"});
}

TEST_CASE("mutants: a value in a string is code, the words around it are not (ADR 0099)") {
  const std::string text = "const s = `n < 1 ${n > 0 ? `left ${n + 1} < 7` : 'none'} not 5`;\n"
                           "log(`${all.filter((x) => !x.done)\n"
                           "  .length === 2 && ok}`);\n"
                           "const plain = 'a ${n > 0}';\n";
  const auto js = changes("javascript", text);
  CAPTURE(base::join(js, "\n"));
  CHECK(has(js, "compare: const s = `n < 1 ${n >= 0 ? `left ${n + 1} < 7` : 'none'} not 5`;"));
  CHECK(has(js, "constant: const s = `n < 1 ${n > 1 ? `left ${n + 1} < 7` : 'none'} not 5`;"));
  CHECK(has(js, "condition: const s = `n < 1 ${n > 0 ? 'none' : `left ${n + 1} < 7`} not 5`;"));
  CHECK(has(js, "arithmetic: const s = `n < 1 ${n > 0 ? `left ${n - 1} < 7` : 'none'} not 5`;"));
  CHECK(has(js, "constant: const s = `n < 1 ${n > 0 ? `left ${n + 0} < 7` : 'none'} not 5`;"));
  CHECK(has(js, "logic: log(`${all.filter((x) => x.done)"));
  CHECK(has(js, "compare: .length !== 2 && ok}`);"));
  CHECK(has(js, "constant: .length === 3 && ok}`);"));
  CHECK(has(js, "logic: .length === 2 || ok}`);"));
  CHECK(has(js, "call: ;"));
  CHECK(js.size() == 10);
  CHECK(changes("javascript", text, {3}).size() == 3);  // only in the lines that are asked for

  const auto py = changes("python", "size = f\"{a if c else b:>{width}} {total + 1!r} {{x > 1}}\"\nplain = \"{n + 1}\"\n");
  CAPTURE(base::join(py, "\n"));
  CHECK(has(py, "condition: size = f\"{a if not (c) else b:>{width}} {total + 1!r} {{x > 1}}\""));
  CHECK(has(py, "arithmetic: size = f\"{a if c else b:>{width}} {total - 1!r} {{x > 1}}\""));
  CHECK(has(py, "constant: size = f\"{a if c else b:>{width}} {total + 0!r} {{x > 1}}\""));
  CHECK(py.size() == 3);
}

TEST_CASE("mutants: some of many, the same for the same seed, from every kind") {
  std::vector<Mutant> all;
  for (int i = 0; i < 100; ++i) {
    Mutation m;
    m.kind = i < 90 ? "constant" : "compare";
    m.line = i;
    m.from = static_cast<std::size_t>(i);
    all.push_back({"a.cpp", m});
  }
  const auto a = choose_mutants(all, 10, "lib:x.G1"), b = choose_mutants(all, 10, "lib:x.G1"), c = choose_mutants(all, 10, "lib:x.G2");
  REQUIRE(a.size() == 10);
  auto lines = [](const std::vector<Mutant>& of) {
    std::vector<int> out;
    for (const auto& m : of) out.push_back(m.change.line);
    return out;
  };
  CHECK(lines(a) == lines(b));
  CHECK(lines(a) != lines(c));
  CHECK(std::ranges::count(a, std::string("compare"), [](const Mutant& m) { return m.change.kind; }) == 5);  // the rare kind is not drowned
  CHECK(choose_mutants(all, 200, "x").size() == 100);
  CHECK(choose_mutants(all, 0, "x").empty());
}

namespace {

// A project whose tests look at the text of the code: "strong" passes only with the right one, "weak" always; a text with
// "return n + 0" does not build.
class Reading final : public IRig {
 public:
  explicit Reading(const test::CodeProject& p) : tree_(p.path()), right_(test::read(p.path() / kFile)) {}
  [[nodiscard]] fs::path tree() const override { return tree_; }
  Result<void> sync() override { return {}; }
  [[nodiscard]] bool compiles() const override { return dear; }
  Result<BuildResult> build(const std::vector<std::string>& tests = {}) override {
    asked = tests;
    ++builds;
    BuildResult b;
    b.ok = !contains(test::read(tree_ / kFile), "return n + 0");
    return b;
  }
  Result<std::vector<std::string>> tests() override { return std::vector<std::string>{"strong", "weak"}; }
  Result<TestRan> run(const std::string& test, bool, std::chrono::seconds limit = {}) override {
    TestRan r;
    const bool changed = test::read(tree_ / kFile) != right_;
    if (changed) limits.push_back(limit);
    r.timed_out = hangs && changed;
    r.passed = !broken && test != fails && !r.timed_out && (test == "weak" || !changed);
    r.lines[kFile] = {2, 3, 4, 5, 7};
    return r;
  }
  static constexpr const char* kFile = "blocks/io/impl/io.cpp";
  std::vector<std::string> asked;
  int builds = 0;
  bool broken = false, hangs = false, dear = true;
  std::string fails;  // this one, always
  std::vector<std::chrono::seconds> limits;  // of the runs with a change

 private:
  fs::path tree_;
  std::string right_;
};

struct Io {
  explicit Io(std::string push = "  if (n > 3) return 0;\n  return n + 1;\n") : body(std::move(push)) {}
  std::string body;  // of push(), two lines
  test::CodeProject project{{{"words.ksl", test::words_ksl("type table\n")},
                             {"io/block.ksl", "@block io\npurpose rings\nkind    leaf\nthread  any\nfn      push(n) -> int\npart    ring io.cpp io.hpp\ngive    ring.G1 builds(table) ev=push\nproof   ring.G1 \"strong\"\n"
                                              "give    ring.G2 decodes(table) ev=push\nproof   ring.G2 \"weak\"\ngive    ring.G3 stores(table) ev=other\n"},
                             {"io/api/io.hpp", "#pragma once\nint push(int n);\nint other(int n);\n"},
                             {"io/impl/io.cpp", "#include \"io.hpp\"\nint push(int n) {\n" + body + "}\nint other(int n) {\n  return n - 5;\n}\n"}}};
  project::Schema schema = project.schema();
  analysis::UnitGraph graph = project.units();
  guarantees::Assembly a = guarantees::assemble(schema, graph);
  Reading rig{project};
};

}  // namespace

TEST_CASE("mutants: a strong test kills them, a weak one does not, what does not build is not counted") {
  Io io;
  const auto before = test::read(io.project.path() / Reading::kFile);
  const auto strong = check_guarantee(io.rig, io.a, "io:ring.G1", {.most = 20});
  REQUIRE_MESSAGE(strong, (strong ? "" : strong.error().str()));
  CHECK(strong->tests == std::vector<std::string>{"strong"});
  CHECK(io.rig.asked == std::vector<std::string>{"strong"});  // only what the tests need is built
  // n > 3: >=, 4, the condition; 0: 1; n + 1: n - 1, nothing at all, and n + 0 does not build. Nothing of other(): its line runs too,
  // but it is no evidence.
  CHECK(strong->killed == 6);
  CHECK(strong->alive == 0);
  CHECK(strong->broken == 1);
  CHECK(strong->kill_rate() == doctest::Approx(1));
  const auto weak = check_guarantee(io.rig, io.a, "io:ring.G2", {.most = 20});
  REQUIRE(weak);
  CHECK(weak->killed == 0);
  CHECK(weak->alive == 6);
  CHECK(weak->kill_rate() == doctest::Approx(0));
  REQUIRE(weak->survivors.size() == 6);
  CHECK(contains(to_text(*weak), "blocks/io/impl/io.cpp:3"));
  CHECK(contains(to_text(*weak), "0 of 6"));
  CHECK(test::read(io.project.path() / Reading::kFile) == before);  // the copy is as it was
}

TEST_CASE("mutants: what the tests of a guarantee miss and another test notices is no gap") {
  Io io;
  const auto weak = check_guarantee(io.rig, io.a, "io:ring.G2", {.most = 20, .others = {"strong", "weak"}});
  REQUIRE_MESSAGE(weak, (weak ? "" : weak.error().str()));
  CHECK(weak->tests == std::vector<std::string>{"weak"});
  CHECK(weak->killed == 0);
  CHECK(weak->alive == 6);
  CHECK(weak->elsewhere.size() == 6);
  CHECK(weak->kill_rate() == doctest::Approx(0));  // of its own tests, as before
  CHECK(weak->noticed() == doctest::Approx(1));
  CHECK(weak->survivors.empty());
  CHECK(contains(to_text(*weak), "notice 0 of 6 small wrong changes (0%), other tests 6 more"));
  CHECK(io.rig.asked == std::vector<std::string>{"weak", "strong"});  // each is built once

  // One that fails without any change would notice everything: it is not asked.
  io.rig.fails = "strong";
  const auto alone = check_guarantee(io.rig, io.a, "io:ring.G2", {.most = 20, .others = {"strong"}});
  REQUIRE(alone);
  CHECK(alone->elsewhere.size() == 0);
  CHECK(alone->noticed() == doctest::Approx(0));
  CHECK(alone->survivors.size() == 6);
}

TEST_CASE("mutants: what the tests said of a change is kept for the next guarantee of the same code") {
  Io io;
  Seen seen;
  const std::vector<std::string> others = {"strong", "weak"};
  const auto strong = check_guarantee(io.rig, io.a, "io:ring.G1", {.most = 20, .others = others, .seen = &seen});
  REQUIRE_MESSAGE(strong, (strong ? "" : strong.error().str()));
  CHECK(strong->killed == 6);
  CHECK(strong->broken == 1);
  const auto builds = io.rig.builds;
  const auto runs = io.rig.limits.size();
  CHECK(runs == 12);  // every test was asked of each change that builds
  const auto weak = check_guarantee(io.rig, io.a, "io:ring.G2", {.most = 20, .others = others, .seen = &seen});
  REQUIRE(weak);
  CHECK(weak->killed == 0);
  CHECK(weak->elsewhere.size() == 6);
  CHECK(weak->broken == 1);
  CHECK(io.rig.builds == builds + 1);  // the one without a change
  CHECK(io.rig.limits.size() == runs);
  // A few of many: the same few for every guarantee of the block.
  for (const int most : {2, 3, 4, 5}) {
    CAPTURE(most);
    Io few("  const int a = 10, b = 200, c = 3000, d = 40000;\n  return n * a + n * b + n * c + n * d;\n");
    Seen of_few;
    REQUIRE(check_guarantee(few.rig, few.a, "io:ring.G1", {.most = most, .others = others, .seen = &of_few}));
    const auto once = few.rig.builds;
    REQUIRE(check_guarantee(few.rig, few.a, "io:ring.G2", {.most = most, .others = others, .seen = &of_few}));
    CHECK(few.rig.builds == once + 1);
  }
  // Where nothing is built nobody is asked before he is needed.
  Io script;
  script.rig.dear = false;
  Seen of_script;
  REQUIRE(check_guarantee(script.rig, script.a, "io:ring.G1", {.most = 20, .others = others, .seen = &of_script}));
  CHECK(script.rig.limits.size() == 6);
  const auto later = check_guarantee(script.rig, script.a, "io:ring.G2", {.most = 20, .others = others, .seen = &of_script});
  REQUIRE(later);
  CHECK(later->elsewhere.size() == 6);
  CHECK(script.rig.limits.size() == 12);
  // After a test that ran without end the others are asked only when somebody needs them.
  Io slow;
  slow.rig.hangs = true;
  Seen of_slow;
  const auto first = check_guarantee(slow.rig, slow.a, "io:ring.G1", {.most = 20, .others = others, .seen = &of_slow});
  REQUIRE(first);
  CHECK(first->killed == 6);
  CHECK(slow.rig.limits.size() == 6);
  const auto second = check_guarantee(slow.rig, slow.a, "io:ring.G2", {.most = 20, .others = others, .seen = &of_slow});
  REQUIRE(second);
  CHECK(second->killed == 6);
  CHECK(slow.rig.limits.size() == 12);
}

TEST_CASE("mutants: code that offers nothing to change says nothing of its tests") {
  GuaranteeCheck c;
  c.ref = "io:ring.G1";
  c.broken = 2;
  CHECK(contains(to_text(c), "nothing"));
  CHECK_FALSE(contains(to_text(c), "0 of 0"));
}

TEST_CASE("mutants: no more than asked for, those that do not build are made up for") {
  Io io;
  for (const int most : {1, 2, 4}) {
    CAPTURE(most);
    const auto r = check_guarantee(io.rig, io.a, "io:ring.G2", {.most = most});
    REQUIRE(r);
    CHECK(r->killed + r->alive == most);
    CHECK(r->broken <= most);
  }
}

TEST_CASE("mutants: a test that runs without end because of the change is stopped soon, and has noticed it") {
  Io io;
  io.rig.hangs = true;
  const auto r = check_guarantee(io.rig, io.a, "io:ring.G2", {.most = 20});
  REQUIRE(r);
  CHECK(r->killed == 6);
  CHECK(io.rig.limits.size() == 6);
  for (const auto limit : io.rig.limits) {
    CHECK(limit >= std::chrono::seconds(5));
    CHECK(limit <= std::chrono::seconds(30));  // the test itself takes no time
  }
}

#ifndef _WIN32
TEST_CASE("mutants: a file outside of the copy, where only a link leads, is not changed") {
  Io io;
  const test::TempDir elsewhere("elsewhere");
  const auto impl = io.project.path() / "blocks/io/impl";
  const auto shared = elsewhere.path() / "impl";
  fs::copy(impl, shared);
  fs::remove_all(impl);
  fs::create_directory_symlink(shared, impl);
  const auto r = check_guarantee(io.rig, io.a, "io:ring.G1", {.most = 20});
  REQUIRE_FALSE(r);
  CHECK(contains(r.error().message, "blocks/io/impl/io.cpp lies outside of the copy"));
  CHECK(io.rig.builds <= 1);  // as it is, before any change
}
#endif

TEST_CASE("mutants: a guarantee without a test, or with one that fails, is no case for mutants") {
  Io io;
  const auto none = check_guarantee(io.rig, io.a, "io:ring.G3", {.most = 20});
  REQUIRE_FALSE(none);
  CHECK(contains(none.error().message, "no test"));
  io.rig.broken = true;
  const auto fails = check_guarantee(io.rig, io.a, "io:ring.G1", {.most = 20});
  REQUIRE_FALSE(fails);
  CHECK(contains(fails.error().message, "strong"));
  CHECK_FALSE(check_guarantee(io.rig, io.a, "io:ring.G9", {.most = 20}));
}
