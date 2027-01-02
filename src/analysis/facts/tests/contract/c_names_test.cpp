// C may name a variable with a word that C++ keeps for itself: const char* class. The grammar is that of C++ (T-0039).
#include <doctest/doctest.h>

#include <map>
#include <nlohmann/json.hpp>
#include <string>

#include "kk/analysis/cpp_facts.hpp"
#include "kk/base/text.hpp"

using namespace kk;

namespace {

// What a file says: its definitions with their calls, uses and writes, its symbols with their parameters, its calls.
std::string facts(const std::string& text, const std::string& file = {}) {
  const auto f = analysis::analyze_cpp(text, true, file);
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
        "function f 1-1: .b1 b2 |  | \ndata l 2-2: b3 | X type | \nfunction f auto, T& a\ncall b1:1\ncall b2:1\ncall b3:2\n");
}

TEST_CASE("c names: a name that the file has already is not taken for another one") {
  const auto f = facts("int clas_(int a) { return a; }\nint f(int a) { int class; class = clas_(a); return b1(class); }\n");
  CHECK(f == "function clas_ 1-1:  |  | \nfunction f 2-2: b1 clas_ |  | \nfunction clas_ int, int a\nfunction f int, int a\ncall clas_:2\ncall b1:2\n");
}

// A word of C++ among the arguments of a macro says nothing of the same word elsewhere: wx/buffer.h lost all its classes.
TEST_CASE("c names: in a file of C++ each word is the one of C++, whatever a macro is given") {
  const std::map<std::string, std::string> said = {
      {"template", "template <class T> struct S { int f() { return g(); } };"},
      {"operator", "struct S { int operator()(int a) { return h(a); } S& operator=(const S& s) { return k(s); } bool operator<(int a) { return m(a); } };"},
      {"new", "int f() { return h(new int); }\nint k(char* b) { return m(new (b) int); }"},
      {"delete", "void f(int* p) { delete p; g(p); }\nvoid k(int* p) { delete[] p; m(p); }"},
      {"decltype", "struct S { decltype(auto) f() { return g(); } };"},
      {"not", "bool f(bool a) { return not a and g(a); }"},
      {"compl", "int f(int a) { return compl a + g(a); }"},
      {"try", "int f() { try { g(); } catch (...) { h(); } return 1; }"},
      {"throw", "int f() { throw g(); }\nint k() throw() { return m(); }"},
      {"class", "class S { int f() { return g(); } };"},
      {"typename", "template <typename T> struct S { typename T::x f() { return g(); } };"},
      {"namespace", "namespace n { int f() { return g(); } }"},
      {"explicit", "struct S { explicit S(int a) : b(g(a)) {} int b; };"},
      {"virtual", "struct S { virtual int f() { return g(); } };"},
      {"mutable", "struct S { mutable int a = g(); int f() { return h(); } };"},
      {"using", "using A = int;\nint f() { return g(); }"},
      {"concept", "template <class T> concept C = true;\nint f() { return g(); }"},
      {"requires", "template <class T> requires true int f(T a) { return g(a); }"},
  };
  for (const auto& [word, code] : said) {
    CAPTURE(word);
    const auto want = facts("int z;\n" + code + "\n").substr(facts("int z;\n").size());
    REQUIRE(base::contains(want, "call "));
    for (const std::string line : {"LIB_A(-Wno-x-@-y);", "LIB_A(x-@);", "LIB_A(1, @);", "LIB_A(@);"}) {
      CAPTURE(line);
      const auto got = facts(with(line, word) + "\n" + code + "\n");
      for (std::size_t from = 0; from < want.size();) {  // each line of it
        const auto to = want.find('\n', from);
        CHECK(base::contains("\n" + got, "\n" + want.substr(from, to - from + 1)));
        from = to + 1;
      }
    }
  }
  const auto f = facts("template <int N, typename = E<sizeof...(N) >= 2>, typename = E<(N == 2)>> int f(int a) { return g(a); }\n");
  CHECK(base::contains(f, "function f 1-1: g | E | \n"));
  CHECK(f.ends_with(", int a\ncall g:1\n"));
}

TEST_CASE("c names: a header for both languages keeps to each of them") {
  const auto f = facts("#ifdef __cplusplus\nclass K { int f() { return g1(); } };\nextern \"C\" {\n#endif\nstruct S { int class; int *new; };\nstatic int f(struct S *s, int class) { s->class = class; return g2(class, s->new); }\n#ifdef __cplusplus\n}\n#endif\n");
  CHECK(base::contains(f, "type K 2-2: "));
  CHECK(base::contains(f, "function f 6-6: g2 | S | \n"));
  CHECK(base::contains(f, "function f int, struct S * s, int class\n"));
}

TEST_CASE("c names: a function and a type of C may have such a name, also where nothing else does") {
  CHECK(facts("int new(int a) { return b1(a); }\nint h(int a) { return new(a); }\nstruct x *delete(int a) { return b2(a); }\nvoid k(void) { delete(1); }\n") ==
        "function new 1-1: b1 |  | \nfunction h 2-2: new |  | \nfunction delete 3-3: b2 | x | \nfunction k 4-4: delete |  | \nfunction new int, int a\nfunction h int, int a\nfunction delete struct x *, int a\nfunction k void\n"
        "call b1:1\ncall new:2\ncall b2:3\ncall delete:4\n");
  const auto f = facts("typedef int template;\ntemplate t1(template a) { return b1(a); }\nint t2(int class, int n) { return tab[n] < class && n > 0; }\n");
  CHECK(base::contains(f, "function t1 2-2: b1 | template | \n"));
  CHECK(base::contains(f, "function t2 3-3:  | tab | \n"));
}

// Where a word of C++ stands behind another word that says how, and not of what type, it is no name.
TEST_CASE("c names: a small file of C++ needs no other sign of it") {
  CHECK(facts("static decltype(g()) x = h();\n").starts_with("data x 1-1: "));
  CHECK(facts("constexpr decltype(x) z = h();\n").starts_with("data z 1-1: "));
  CHECK_FALSE(base::contains(facts("inline decltype(auto) f() { return g(); }\n"), "decltype |"));
  for (const std::string code : {"bool f(bool a, bool b) { return a and not (b); }", "int f(int a, int b) { return a bitand compl (b); }", "task f(int* p) { co_return new (p) T; }", "task f(bool x) { co_await not (x); }"}) {
    CAPTURE(code);
    const auto f = facts(code + "\n");
    for (const char* word : {"call not", "call compl", "call new"}) CHECK_FALSE(base::contains(f, word));
  }
  const auto f = facts("LIB_KEY(operator)\nstruct S { operator bool() const { return g(); } int k() { return h(); } };\n");
  CHECK(base::contains(f, "function S::operator bool 2-2: g "));
  CHECK(base::contains(f, "function S::k 2-2: h "));
  CHECK_FALSE(base::contains(f, "S::g"));
}

TEST_CASE("c names: what a file is called says what it is written in") {
  const std::string c = "struct s { int class; struct s *new; };\nint k(struct s *template) { template->class = 1; return g(template->new->class); }\n";
  for (const std::string line : {"void e(void) { asm volatile(\"mfence\" ::: \"memory\"); }", "void e(int a) { asm(\"cpuid\" : \"=a\"(a) :: \"ebx\"); }", "int e(char *arg) { char *operator = (char *)arg; return h(operator); }",
                                 "int e(int c) { int operator = (c == 1) ? 1 : 2; return operator; }", "int e(int template) { return template < 5; }", "void e(int a) { if (a) { h(); } catch(3); }",
                                 "void e(int a) { if (a) goto public; h();\npublic:\n  h(); }", "[[nodiscard, gnu::pure]] int f(int a);", "#if !defined(SWIG) && defined(__cplusplus)\ntemplate <class T> struct A {};\n#endif",
                                 "#define CXX __cplusplus\n#if CXX\ntemplate <class T> struct A {};\n#endif", "#if 0\ntemplate <class T> struct A {};\n#endif"}) {
    CAPTURE(line);
    CHECK(base::contains(facts(line + "\n" + c, "src/x.c"), ": g | s | \n"));
  }
  // Without a name, or in a header, where only what it says can tell.
  for (const std::string line : {"void e(void) { asm volatile(\"mfence\" ::: \"memory\"); }", "static inline void e(int a) { __asm__ __volatile__(\"cpuid\" : \"=a\"(a) :: \"ebx\"); }", "int e(int template) { return template < 5; }",
                                 "[[nodiscard, gnu::pure]] int f(int a);", "#if !defined(SWIG) && defined(__cplusplus)\ntemplate <class T> struct A {};\n#endif"}) {
    CAPTURE(line);
    CHECK(base::contains(facts(line + "\n" + c, "src/x.h"), ": g | s | \n"));
    CHECK(base::contains(facts(line + "\n" + c), ": g | s | \n"));
  }
  // In a file of C++ none of these words is ever a name.
  const std::string cpp = "LIB_KEY(x, decltype);\nint f(int a) { return LIB_OP(a, new) + g(a); }\n";
  CHECK(facts(cpp, "x.cpp") == facts(cpp, "x.hh"));
  CHECK_FALSE(base::contains(facts("LIB(new);\nauto p = new (q) T;\n", "x.cc"), "call new"));
}
