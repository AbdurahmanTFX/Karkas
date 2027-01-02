// What the project's own build says of a file goes before its name and its text (docs/adr/0133).
#include <doctest/doctest.h>

#include <algorithm>
#include <string>

#include "kk/analysis/commands.hpp"
#include "kk/analysis/cpp_facts.hpp"
#include "kk/base/text.hpp"

using namespace kk;

namespace {

std::string said(const std::string& text, const std::string& file, const analysis::FileBuild* build = nullptr) {
  const auto f = analysis::analyze_cpp(text, true, file, build);
  std::string out;
  for (const auto& d : f.defs) out += d.kind + " " + d.name + " " + std::to_string(d.from) + "-" + std::to_string(d.to) + ": " + base::join(d.calls, " ") + "\n";
  for (const auto& s : f.symbols) out += "shown " + s.kind + " " + s.scope + "::" + s.name + "\n";
  for (const auto& r : f.refs) out += r.kind + " " + (r.system ? "<" : "") + r.target + ":" + std::to_string(r.line) + "\n";
  return out;
}

const analysis::FileBuild kC{.lang = "c", .includes = {}, .macros = {}}, kCpp{.lang = "cpp", .includes = {}, .macros = {}};

}  // namespace

TEST_CASE("build says: a header is of the language its build takes it for, whatever its text looks like") {
  // Only a C++ file includes it: `new (a)` is its word, though what stands before looks like C.
  const std::string cpp = "#define MAKE(T) new T\nstruct S { int a; };\ninline int f(int a) { return LIB_OP(a, new) + g(a); }\n";
  CHECK(said(cpp, "x.h", &kCpp) == said(cpp, "x.hpp"));
  // Only C files include it: what a sign of C++ seems to be is a name of C.
  const std::string c = "struct s { int class; struct s *new; };\n#define BOTH using namespace\nint k(struct s *this) { this->class = 1; return g(this->new->class); }\n";
  CHECK(said(c, "x.h", &kC) == said(c, "x.c"));
  // The name of the file is no better than the build: g++ compiles ring.c as C++.
  const std::string both = "int f(int a) { return LIB_OP(a, new) + g(a); }\n";
  CHECK(said(both, "x.c", &kCpp) == said(both, "x.cpp"));
  // Without a word of it everything is as before.
  const analysis::FileBuild none;
  for (const auto& text : {cpp, c, both}) {
    for (const char* file : {"x.h", "x.c", "x.cpp"}) CHECK(said(text, file, &none) == said(text, file));
  }
}

TEST_CASE("build says: a macro helps where the parser loses its way, and changes nothing where it does not") {
  const analysis::FileBuild b{.lang = "cpp", .includes = {}, .macros = {{"LIB_BEGIN", "namespace lib {"}, {"LIB_END", "}"}, {"LIB_CALL", ""}, {"LIB_ON", ""}}};
  const std::string odd = "LIB_BEGIN\nint f(int a) { return g(a); }\nLIB_END\n";
  CHECK(base::contains(said(odd, "x.cpp", &b), "function f 2-2: g\n"));
  const std::string plain = "int f(int a) { return g(a); }\nint LIB_CALL h(int a) { return f(a); }\n";
  CHECK(said(plain, "x.cpp", &b) == said(plain, "x.cpp"));
  const auto hashes = [](const analysis::FileFacts& f) {
    std::string out;
    for (const auto& d : f.defs) out += d.hash + " ";
    return out + f.rest;
  };
  CHECK(hashes(analysis::analyze_cpp(plain, true, "x.cpp", &b)) == hashes(analysis::analyze_cpp(plain, true, "x.cpp")));
}

TEST_CASE("build says: what was read without the macros stays as it was, where they bring more") {
  const analysis::FileBuild b{.lang = "cpp", .includes = {}, .macros = {{"LIB_CLASS", "class __attribute__((packed))"}, {"log_debug", "(void)"}, {"fetch_it", "(fetch_it)"}}};
  const std::string text =
      "LIB_CLASS Box { public: int a; };\n#include \"x.h\"\nint f(int a) { log_debug(a); return g(a); }\nnamespace user { int g(int a) { return fetch_it(a); } }\n";
  const auto with = analysis::analyze_cpp(text, true, "x.cpp", &b), without = analysis::analyze_cpp(text, true, "x.cpp");
  CHECK(std::ranges::any_of(with.defs, [](const auto& d) { return d.kind == "type" && d.name == "Box"; }));
  CHECK(std::ranges::none_of(without.defs, [](const auto& d) { return d.name == "Box"; }));
  for (const auto& d : without.defs) {
    const auto it = std::ranges::find_if(with.defs, [&](const auto& x) { return x.kind == d.kind && x.name == d.name && x.from == d.from; });
    REQUIRE(it != with.defs.end());
    CHECK(it->hash == d.hash);
    CHECK(it->calls == d.calls);
  }
  for (const auto& r : without.refs) {
    CHECK(std::ranges::any_of(with.refs, [&](const auto& x) { return x.kind == r.kind && x.target == r.target && x.line == r.line; }));
  }
  CHECK(std::ranges::is_sorted(with.defs, {}, &analysis::DefFact::from));
  CHECK(std::ranges::is_sorted(with.refs, {}, &analysis::RefFact::line));
}

TEST_CASE("build says: a macro hides no branch of an #if") {
  const analysis::FileBuild b{.lang = "c", .includes = {}, .macros = {{"HAVE_A", ""}, {"API", ""}}};
  const std::string text = "#ifdef HAVE_A\nint API a(void) { return g1(); }\n#else\nint API b(void) { return g2(); }\n#endif\n#ifndef HAVE_A\nint API c(void) { return g3(); }\n#endif\n";
  const auto f = said(text, "x.c", &b);
  for (const char* d : {"function a 2-2: g1", "function b 4-4: g2", "function c 7-7: g3"}) CHECK_MESSAGE(base::contains(f, d), f);
}

TEST_CASE("build says: an include that is named by a macro is that include") {
  const analysis::FileBuild b{.lang = "c", .includes = {}, .macros = {{"CONF_H", "\"my/conf.h\""}, {"SYS_H", "<sys/conf.h>"}, {"ODD_H", "\""}}};
  const std::string text = "#include \"first.h\"\n\n#include CONF_H\n#  include SYS_H // here\n#include ODD_H\n#include NOT_SAID\nint a;\n";
  const auto f = said(text, "x.c", &b);
  CHECK(base::contains(f, "include first.h:1\ninclude my/conf.h:3\ninclude <sys/conf.h:4\n"));
  CHECK_FALSE(base::contains(f, ":5\n"));
  CHECK_FALSE(base::contains(f, ":6\n"));
  CHECK_FALSE(base::contains(said(text, "x.c"), "my/conf.h"));
}
