// What a file of C or C++ names of others: the places it calls a function from, the files it includes.
#include <doctest/doctest.h>

#include <chrono>
#include <string>

#include "kk/analysis/cpp_facts.hpp"
#include "kk/base/text.hpp"

using namespace kk;

namespace {

// "scope::name:line" of every call, in the order of the file.
std::string calls(const std::string& text) {
  std::string out;
  for (const auto& r : analysis::analyze_cpp(text, true).refs) {
    if (r.kind == "call") out += (out.empty() ? "" : " ") + (r.scope.empty() ? "" : r.scope + "::") + r.target + ":" + std::to_string(r.line);
  }
  return out;
}

// "kind name from-to: calls" of every definition.
std::string definitions(const std::string& text) {
  std::string out;
  for (const auto& d : analysis::analyze_cpp(text, true).defs) {
    out += d.kind + " " + d.name + " " + std::to_string(d.from) + "-" + std::to_string(d.to) + ": " + base::join(d.calls, " ") + "\n";
  }
  return out;
}

}  // namespace

TEST_CASE("refs: a constructor calls what gives its members and bases their first values (T-0036)") {
  CHECK(calls("S::S() : a{f1()}, b(f2()) { f3(); }\n") == "f1:1 f2:1 f3:1");
  CHECK(calls("template <class T>\nV<T>::V(int p)\n    : base<T>(f1(p)),\n      n::other{f2()},\n      m([&] { return f3(); }()) {}\n") == "f1:3 f2:4 f3:5");
  CHECK(calls("struct K {\n  K(int f) : a(f(1)), b(f2(f)) {}\n  int a, b;\n};\n") == "f2:2");  // f is its own parameter
  CHECK(calls("U::U() try : a(f1()) {\n  f2();\n} catch (...) {\n  f3();\n}\n") == "f1:1 f2:2 f3:4");
}

TEST_CASE("refs: what a variable, a member and a parameter begin with is called too (T-0036)") {
  CHECK(calls("static const int a = f1();\nint b{f2()}, c(f3(1));\nauto d = [] { return f4(); };\n") == "f1:1 f2:2 f3:2 f4:3");
  CHECK(calls("struct K {\n  int a = f1();\n  static constexpr int b{f2()};\n  struct I { int c = f3(); } i{f4()};\n  void g(int n = f5());\n};\n") == "f1:2 f2:3 f3:4 f4:4 f5:5");
  CHECK(calls("int g(int a = f1(), int b = f2());\nint h(int c = f3()) { return c; }\n") == "f1:1 f2:1 f3:2");
  CHECK(calls("static const row t[] = {\n  {\"a\", CAST(one)},\n  {\"b\", 0},\n};\n") == "CAST:2");
  CHECK(calls("struct R { int n; } r = {f1()};\nenum E { A = f2() };\n") == "f1:1 f2:2");
  CHECK(calls("struct Q {\n  union { int u = f1(1); };\n  struct { int v = f2(); int w(int f) { return f(1) + f3(); } int x() { return f(2); } } s;\n};\ntypedef struct { int a = f4(3); } T;\n") == "f1:2 f2:3 f3:3 f:3 f4:5");
  CHECK(calls("int a[f1(4)] = {f2()};\nvoid h() {\n  int b[f3()] = {1};\n}\nstruct A {\n  static_assert(f4(1) == 1);\n  using X = decltype(f5());\n};\nstatic_assert(f6());\n") == "f1:1 f2:1 f3:3 f4:6 f5:7 f6:9");
  // noexcept(...) and -> decltype(...) belong to the head of a function wherever it stands, as in the calls of its definition.
  CHECK(calls("void a() noexcept(f1());\nvoid b() noexcept(f2()) {}\nstruct K {\n  void c() noexcept(f3());\n  K() noexcept(f4()) : x(f5()) {}\n  auto d(int f) -> decltype(f6(f)) { return f(1); }\n  int x;\n};\ntemplate <class T, int N = f7()> struct V : B<f8(1)> {};\n") == "f1:1 f2:2 f3:4 f4:5 f5:5 f6:6 f7:9 f8:9");
  CHECK(calls("void b() {\n  auto l = [f = f1(1), this](int a) { return f(a); };\n  f(2);\n}\n") == "f1:2 f:3");
  // What a parameter or a variable points to is no function of that name.
  CHECK(calls("int g(int f(int), int (*h)(int), int &&...k) { int (*m)(int) = f1(h); return f(1) + h(2) + k(3) + m(4) + f2(5); }\n") == "f1:1 f2:1");
  // These call nothing.
  CHECK(calls("int f(int);\nint (*g)(int);\nint h(int) noexcept(true);\nRing r(int);\n") == "");
  CHECK(calls("template <class T> void f(T a) noexcept(noexcept(f1(a)));\nstruct K { void g() noexcept(noexcept(f2())) { f3(); } };\n") == "f1:1 f2:2 f3:2");
  CHECK(calls("int lg(const char *f, ...) __attribute__((format(printf, 1, 2)));\nvoid *m(int) __attribute__((malloc, alloc_size(1)));\nstruct K { int a __attribute__((aligned(8))); };\nextern int b __attribute__((section(\".x\")));\n"
              "void g() { int c __attribute__((aligned(8))); }\n[[deprecated(\"x\")]] int d();\n__declspec(align(8)) int e;\n") == "");
  CHECK(definitions("void g() noexcept(noexcept(f2())) { f3(); }\n") == "function g 1-1: f2 f3\n");
}

TEST_CASE("refs: a call is known by the name of its function, without template arguments and with what stands before it") {
  const std::string text =
      "void f(X& x, Y* y) {\n  x.get<int>(1);\n  x.template put<int>();\n  this->template go<3>();\n  y->Base::out(2);\n  A::template mk<int>();\n  this->a::b::c();\n  get<T>(x);\n  x.~X();\n}\n";
  CHECK(calls(text) == "get:2 put:3 go:4 Base::out:5 A::mk:6 a::b::c:7 get:8 ~X:9");
  CHECK(definitions(text) == "function f 1-10: .get .put .~X A::mk Base::out a::b::c get this.go\n");  // Base::out is none of Y
  // The parser loses an operator that is called by its name behind a class; what it is given is no part of that class.
  const std::string assigns = "K& K::operator=(K&& x) {\n  this->Base::operator=(lib::move(x));\n  return *this;\n}\n";
  CHECK(calls(assigns) == "lib::move:2");
  CHECK(definitions(assigns) == "function K::operator= 1-4: lib::move\n");
}

TEST_CASE("refs: a file named by a macro is no include, for nobody knows which it is (T-0040)") {
  const auto f = analysis::analyze_cpp("#include LIB_CONFIG_H\n#include \"a.h\"\n#include LIB_HEADER(b.h)\n#include <c/d.h>\n#ifdef X\n#include LIB_TREE_H /* why */\n#endif\nint f() { return f1(); }\n", true);
  std::string out;
  for (const auto& r : f.refs) out += r.kind + " " + r.target + (r.system ? " system" : "") + ":" + std::to_string(r.line) + "\n";
  CHECK(out == "include a.h:2\ninclude c/d.h system:4\ncall f1:8\n");
}

TEST_CASE("refs: a statement outside of every function calls what it calls") {
  // The parser takes the macro for a type with its values, and what follows for code of the file.
  CHECK(calls("LIB_A {\n  g1();\n  if (a) { g2(); }\n  return g3();\n}\nint f() { return g4(); }\n") == "g1:2 g2:3 g3:4 g4:6");
}

TEST_CASE("refs: an expression may be as deep as it likes") {
  const auto many = [](const std::string& x, int n) { std::string out; while (n-- > 0) out += x; return out; };
  for (const std::string head : {"int a = ", "int g() { return "}) {
    const std::string tail = head.contains('{') ? "; }\nint h() { return z(); }\n" : ";\nint h() { return z(); }\n";
    CHECK(calls(head + "f(1)" + many("+f(1)", 60000) + tail).ends_with(" z:2"));
    CHECK(calls(head + many("f(", 30000) + "1" + many(")", 30000) + tail).ends_with(" z:2"));
  }
  CHECK(calls("int a[] = " + many("{", 30000) + "f(1)" + many("}", 30000) + ";\nint h() { return z(); }\n") == "f:1 z:2");
}

TEST_CASE("refs: what a template is given and what a binding names") {
  CHECK(calls("template <> struct X<f1(1)> {};\ntypedef X<f2(1)> A;\ntemplate <class T> concept C = f3<T>() && requires(T a) { f4(a); };\ntemplate <class T> requires (f5<T>()) void g(T a) { f6(a); }\n") == "f1:1 f2:2 f3:3 f4:3 f5:4 f6:4");
  CHECK(calls("void g() {\n  auto [x, y] = f1(1);\n  x(1);\n  y(2);\n  for (auto& [k, v] : f2()) k(v(1));\n}\n") == "f1:2 f2:5");
  CHECK(calls("int k() { extern int (f)(int); return f(1); }\nint m() { int ((*p))(int); return p(1); }\n") == "f:1");
}

TEST_CASE("refs: thousands of local names are read in a moment") {
  std::string code = "void f() {\n", list = "void g() { int a = 0";
  for (int i = 0; i < 12000; ++i) code += "  auto x" + std::to_string(i) + " = make(y);\n", list += ", b" + std::to_string(i) + " = 1";
  const auto begin = std::chrono::steady_clock::now();
  CHECK(analysis::analyze_cpp(code + "}\n" + list + "; }\n", true).refs.size() == 12000);
  CHECK(std::chrono::steady_clock::now() - begin < std::chrono::seconds(20));  // it took a minute
}

TEST_CASE("refs: names and namespaces as deep as they like end no program") {
  std::string spaces, name = "void ", close;
  for (int i = 0; i < 20000; ++i) spaces += "namespace a { ", close += "}";
  for (int i = 0; i < 100000; ++i) name += "a::";
  CHECK_NOTHROW(analysis::analyze_cpp(spaces + "void f() { g(); }\n" + close, true));
  CHECK_NOTHROW(analysis::analyze_cpp(name + "f() { g(); }\nint h() { return k(); }\n", true));
}
