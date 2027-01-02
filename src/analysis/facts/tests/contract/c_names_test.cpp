// C may name a variable with a word that C++ keeps for itself: const char* class. The grammar is that of C++ (T-0039).
#include <doctest/doctest.h>

#include <nlohmann/json.hpp>
#include <string>

#include "kk/analysis/cpp_facts.hpp"
#include "kk/base/text.hpp"

using namespace kk;

namespace {

// What a file says: its definitions with their calls, uses and writes, its symbols with their parameters, its calls.
std::string facts(const std::string& text) {
  const auto f = analysis::analyze_cpp(text, true);
  std::string out;
  for (const auto& d : f.defs) {
    out += d.kind + " " + d.name + " " + std::to_string(d.from) + "-" + std::to_string(d.to) + ": " + base::join(d.calls, " ") + " | " + base::join(d.uses, " ") + " | " + base::join(d.writes, " ") + "\n";
  }
  for (const auto& s : f.symbols) {
    out += s.kind + " " + s.name;
    if (!s.signature.empty()) {
      const auto sig = nlohmann::json::parse(s.signature);
      out += " " + sig.value("ret", "");
      for (const auto& p : sig["params"]) out += ", " + p[0].get<std::string>() + " " + p[1].get<std::string>();
    }
    out += "\n";
  }
  for (const auto& r : f.refs) out += r.kind + " " + r.target + ":" + std::to_string(r.line) + "\n";
  return out;
}

std::string with(std::string text, const std::string& word) {
  for (auto i = text.find('@'); i != std::string::npos; i = text.find('@', i + word.size())) text.replace(i, 1, word);
  return text;
}

}  // namespace

TEST_CASE("c names: a word of C++ that names a variable, a member or a parameter is a name") {
  const std::string text =
      "#include <new>\n"
      "struct S { int @; int (*q)(int @); struct x *p, **@2; unsigned @3:3; };\n"
      "struct T { struct x *@; unsigned @:3; int z; };\n"
      "int f(int a) { const char *@; @ = b1(a); if (@) b2(@); return b3(@, 1); }\n"
      "int g(struct x *@, int b) { @->n = c1(b); return c2(@->n[1]) + @->k; }\n"
      "static int h(int @) { int z = @ + d1(@); for (@ = 0; @ < 5; @++) d2(z); return a ? @ : z; }\n"
      "int k(struct S *s, int @[2]) { s->@ = @[1]; return s->@ + s->@(f1()) + sizeof(@); }\n"
      "int last(int a) { return e1(a); }\n";
  const auto want = facts(with(text, "word"));
  REQUIRE(base::contains(want, "function k 7-7: .word f1 | S | \n"));
  REQUIRE(base::contains(want, "function last 8-8: e1 |  | \n"));
  for (const std::string word : {"class", "new", "template", "typename", "decltype", "namespace", "try", "explicit", "virtual", "using", "delete", "mutable", "concept", "requires", "throw", "compl", "operator", "private", "this", "final"}) {
    CAPTURE(word);
    auto said = facts(with(text, word));
    for (auto i = said.find(word); i != std::string::npos; i = said.find(word, i + 4)) {
      if (said.compare(i, word.size() + 2, word + ":1") != 0) said.replace(i, word.size(), "word");  // not the <new> of line 1
    }
    CHECK(said == want);
  }
}

TEST_CASE("c names: a struct may have such a name, and a function too where no word of C++ could stand") {
  CHECK(facts("struct class {\n  int a;\n};\nstatic const struct class *find(struct class *class) { return b1(class); }\nint try(char *a) { return b2(a); }\nint last(void) { return try(0); }\n") ==
        "type class 1-3:  |  | \nfunction find 4-4: b1 |  | \nfunction try 5-5: b2 |  | \nfunction last 6-6: try |  | \n"
        "struct class\nfunction find const struct class *, struct class * class\nfunction try int, char * a\nfunction last int\ncall b1:4\ncall b2:5\ncall try:6\n");
}

TEST_CASE("c names: what C++ means by its words stays what it is") {
  const std::string cpp =
      "namespace n {\ntemplate <class T, class = int, typename... A, typename = void, template <class, class> class M, class U = M<T, int>, class>\nclass K : public B {\n public:\n  K() = default;\n  K(const K&) = delete;\n"
      "  virtual ~K() noexcept;\n  explicit K(int a) : a_(new int(a)) {}\n  void operator delete(void* p);\n  using B::operator=;\n  auto f() const { return [*this, this]() mutable -> int { return g1(this); }; }\n private:\n  int* a_;\n};\n}\n"
      "void h(int* p) {\n  try {\n    delete p;\n    delete[] p;\n    auto q = new (p) int;\n    throw;\n  } catch (...) {\n    throw g2();\n  }\n  auto l = []<class T, class... A>(T a) { return g3(a); };\n  const bool x = not p and true;\n}\n"
      "template <typename T, typename>\nstruct S;\ntemplate <class>\nstruct R {\n  enum class E { a };\n  friend class K;\n  decltype(auto) f() requires true;\n};\nusing namespace n;\n";
  const auto f = facts(cpp);
  CHECK(base::contains(f, "type n::K") == false);
  CHECK(base::contains(f, "type K 2-14: "));
  CHECK(base::contains(f, "function K::K 8-8: "));
  CHECK(base::contains(f, "function K::f 11-11: g1 "));
  CHECK(base::contains(f, "function h 16-27: g2 g3 "));
  CHECK(base::contains(f, "type R 30-35: "));
  CHECK(base::contains(f, "declaration K::operator delete 9-9: "));
  for (const std::string word : {"class", "typename", "template", "delete", "throw", "new", "try"}) {
    CAPTURE(word);
    CHECK_FALSE(base::contains(f, "| " + word + " "));
    CHECK_FALSE(base::contains(f, "call " + word));
  }
}

TEST_CASE("c names: what stands behind an arrow in C++ may be a type") {
  CHECK(facts("template <class T> auto f(T& a) -> decltype(a.b1()) { return b2(a); }\nauto l = [](auto x) -> typename X::type { return b3(x); };\n") ==
        "function f 1-1: .b1 b2 |  | \ndata l 2-2: b3 | X type | \nfunction f auto, T& a\ncall b2:1\ncall b3:2\n");
}

TEST_CASE("c names: a name that the file has already is not taken for another one") {
  const auto f = facts("int clas_(int a) { return a; }\nint f(int a) { int class; class = clas_(a); return b1(class); }\n");
  CHECK(f == "function clas_ 1-1:  |  | \nfunction f 2-2: b1 clas_ |  | \nfunction clas_ int, int a\nfunction f int, int a\ncall clas_:2\ncall b1:2\n");
}
