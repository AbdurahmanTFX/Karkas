// Macros that stand in a declaration: LIB_API int f(void), class LIB_API Ring. To the parser they are types or names (T-0012).
#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <nlohmann/json.hpp>
#include <string>

#include "kk/analysis/cpp_facts.hpp"
#include "kk/base/text.hpp"

using namespace kk;

namespace {

// "kind scope::name: return type" of every symbol, one per line.
std::string symbols(const std::string& text) {
  std::string out;
  for (const auto& s : analysis::analyze_cpp(text, true).symbols) {
    out += s.kind + " " + (s.scope.empty() ? "" : s.scope + "::") + s.name;
    if (!s.signature.empty()) out += ": " + nlohmann::json::parse(s.signature).value("ret", "");
    out += "\n";
  }
  return out;
}

// "kind name" of every definition.
std::string definitions(const std::string& text) {
  std::string out;
  for (const auto& d : analysis::analyze_cpp(text, true).defs) out += d.kind + " " + d.name + "\n";
  return out;
}

}  // namespace

TEST_CASE("macros: a function behind an export macro is that function, with its own return type (T-0012)") {
  CHECK(symbols("LIB_API unsigned lib_version(void);") == "function lib_version: unsigned\n");
  CHECK(symbols("LIB_API library_code lib_get_code(size_t r);") == "function lib_get_code: library_code\n");
  CHECK(symbols("LIB_API library_stream* lib_open(void);") == "function lib_open: library_stream*\n");
  CHECK(symbols("LIB_API const char *lib_name(void);") == "function lib_name: const char *\n");
  CHECK(symbols("LIB_API std::vector<library_code> lib_codes(int a);") == "function lib_codes: std::vector<library_code>\n");
  CHECK(symbols("LIB_API struct library_stream *lib_next(struct library_stream *s);") == "function lib_next: struct library_stream *\n");
  CHECK(symbols("extern LIB_API int lib_close(library_stream* s);") == "function lib_close: int\n");
  CHECK(symbols("LIB_API extern int lib_close(library_stream* s);") == "function lib_close: int\n");
  CHECK(symbols("template <class T, int N>\nLIB_API T lib_get(const T& t);") == "function lib_get: T\n");
  CHECK(symbols("namespace a {\nLIB_INLINE bool operator==(const library_code& x, const library_code& y);\nLIB_API library_code after(int x);\n}\n") ==
        "function a::after: library_code\n");
}

TEST_CASE("macros: how a function is called stands before its name, and there may be several (T-0012)") {
  CHECK(symbols("int LIB_CALL lib_close(library_stream* s);") == "function lib_close: int\n");
  CHECK(symbols("library_stream* LIB_CALL lib_open(void);") == "function lib_open: library_stream*\n");
  CHECK(symbols("ZEXTERN int ZEXPORT deflate(z_streamp strm, int flush);") == "function deflate: int\n");
  // The type may be written in capitals too: it is the one that is a type, or that does not sound like a macro.
  CHECK(symbols("LIB_API BOOL LIB_CALL lib_ready(void);") == "function lib_ready: BOOL\n");
  CHECK(symbols("DWORD WINAPI ThreadProc(void* p);") == "function ThreadProc: DWORD\n");
  CHECK(symbols("LIB_API FILE *lib_file(void);") == "function lib_file: FILE *\n");
  CHECK(symbols("FILE * LIB_CALL lib_file(void);") == "function lib_file: FILE *\n");
  // What the function gives may be a pointer, and the macro stand before the "*".
  CHECK(symbols("int LIB_CALL lib_one(void);\nLibBig LIB_CALL *lib_all(void);\nLibBig LIB_CALL lib_count(void);") ==
        "function lib_one: int\nfunction lib_all: LibBig          *\nfunction lib_count: LibBig\n");
}

TEST_CASE("macros: one that ends a declaration is not its name") {
  CHECK(definitions("extern int lib_count LIB_UNUSED;\nstatic lib_code lib_last LIB_HIDDEN = 3;\nint lib_guarded LIB_GUARDED_BY(lock);\nextern const char LIB_NAME[];") ==
        definitions("extern int lib_count;\nstatic lib_code lib_last = 3;\nint lib_guarded;\nextern const char LIB_NAME[];"));
  CHECK(symbols("typedef lib_new_t lib_old_t LIB_DEPRECATED;\ntypedef struct {\n  int x;\n} __attribute((packed)) lib_point_t;") ==
        symbols("typedef lib_new_t lib_old_t;\ntypedef struct {\n  int x;\n} __attribute__((packed)) lib_point_t;"));
}

TEST_CASE("macros: a class behind an export macro is a class with its methods (T-0012)") {
  const std::string ring = "namespace a {\nclass LIB_API Ring final : public Base {\n public:\n  LIB_API explicit Ring(int n);\n  LIB_API ~Ring();\n  LIB_API library_code pop(int n);\n"
                           "  int size() const { return n_; }\n private:\n  int n_ = 0;\n};\n}\n";
  CHECK(symbols(ring) == "class a::Ring\nmethod a::Ring::pop: library_code\nmethod a::Ring::size: int\n");
  const auto defs = definitions(ring);
  for (const char* want : {"type Ring\n", "function Ring::size\n", "declaration Ring::pop\n"}) CHECK_MESSAGE(defs.find(want) != std::string::npos, defs);
  CHECK(symbols("struct LIB_API Point {\n  int x;\n};\n") == "struct Point\n");
  CHECK(symbols("LIB_PACKED struct Point {\n  int x;\n};\n") == "struct Point\n");
  CHECK(symbols("enum class LIB_API Color : int { red, green };\n") == "enum Color\n");
  CHECK(symbols("template <class T>\nclass LIB_API Box {\n public:\n  T get() const;\n};\n") == "class Box\nmethod Box::get: T\n");
  // Declared here, defined elsewhere: no class yet, and no variable.
  CHECK(definitions("class LIB_API Ring;\nclass LIB_API Other {\n};\n") == "type Other\n");
}

TEST_CASE("macros: a macro in small letters shows by the type beside it") {
  CHECK(symbols("lib_public lib_stream *lib_open (void);\nlib_public lib_code lib_get (void);\nint lib_call lib_close (void);\nlib_code lib_call lib_last (void);") ==
        "function lib_open: lib_stream *\nfunction lib_get: lib_code\nfunction lib_close: int\nfunction lib_last: lib_code\n");
  CHECK(symbols("class lib_api Ring {\n public:\n  class Data *d;\n  explicit lib_inline Ring(int n);\n  lib_inline bool empty() const;\n};") == "class Ring\nmethod Ring::empty: bool\n");
  CHECK(definitions("class Private *d;\nclass Ring ring;") == definitions("Private *d;\nRing ring;"));
  CHECK(symbols("extern int lib_close (void) lib_nothrow lib_nonnull (1);\nint lib_last (void) lib_nothrow { return 1; }") == "function lib_close: int\nfunction lib_last: int\n");
}

TEST_CASE("facts: a function whose name only begins like an operator is a function") {
  CHECK(symbols("int operator_count(int n);\nint operators();\nbool operator==(const lib_code& a, const lib_code& b);\nvoid* operator new(size_t n);") == "function operator_count: int\nfunction operators: int\n");
}

TEST_CASE("macros: an operator keeps its name, and a class what it converts to") {
  const std::string text = "struct Ring {\n  %soperator bool() const { return n > 0; }\n  %sRing& operator=(const Ring& o);\n  %sbool operator()(int a) const;\n  int n;\n};\n";
  const auto with = [&](const std::string& macro) {
    std::string out = text;
    for (auto at = out.find("%s"); at != std::string::npos; at = out.find("%s")) out.replace(at, 2, macro);
    return out;
  };
  CHECK(definitions(with("LIB_API ")) == definitions(with("")));
  CHECK(definitions(with("lib_api ")) == definitions(with("")));
}

TEST_CASE("macros: a macro with arguments stands before a declaration, or holds its return type (T-0012)") {
  CHECK(symbols("LIB_DEPRECATED(\"use lib_new\") void lib_old(void);") == "function lib_old: void\n");
  CHECK(symbols("LIB_API LIB_DEPRECATED_FOR(lib_new) library_code lib_old(void);") == "function lib_old: library_code\n");
  CHECK(symbols("LIB_DECLARE_TYPE(library_stream, lib_stream)\nlibrary_stream *lib_open(void);") == "function lib_open: library_stream *\n");
  CHECK(symbols("int LIB_ATTR(printf, 1, 2) lib_print(const char* f, ...);") == "function lib_print: int\n");
  CHECK(symbols("LIB_PUBLIC(const char *) lib_name(void);") == "function lib_name: const char *\n");
  CHECK(symbols("PyAPI_FUNC(PyObject *) PyList_New(long size);") == "function PyList_New: PyObject *\n");
  CHECK(symbols("XMLPUBFUN(int) XMLCALL xmlClose(void* p);") == "function xmlClose: int\n");
  // The macro may be the function: its name or its body follows.
  CHECK(symbols("int RUN_ALL_TESTS();\ninline int RUN_AGAIN(int n) LIB_NOEXCEPT { return n; }") == "function RUN_ALL_TESTS: int\nfunction RUN_AGAIN: int\n");
}

TEST_CASE("macros: what stands behind the parameters is no part of the function (T-0012)") {
  CHECK(symbols("LIB_API int lib_log(const char* f, ...) LIB_ATTR(printf, 1, 2);") == "function lib_log: int\n");
  const std::string box = "class Box {\n public:\n  LIB_HOST LIB_INLINE Box(int n) LIB_NOEXCEPT : n_(n) {}\n  int size() const LIB_NOEXCEPT { return n_; }\n  void clear() LIB_OVERRIDE;\n  int n_;\n};\n";
  CHECK(symbols(box) == "class Box\nmethod Box::size: int\nmethod Box::clear: void\n");
  CHECK(definitions(box) == definitions("class Box {\n public:\n  Box(int n) : n_(n) {}\n  int size() const { return n_; }\n  void clear();\n  int n_;\n};\n"));
}

TEST_CASE("macros: a class of Qt is read whole") {
  const std::string panel = "QT_BEGIN_NAMESPACE\nclass LIB_API Panel : public QWidget {\n  Q_OBJECT\n  Q_PROPERTY(int width READ width NOTIFY changed)\n public:\n  explicit Panel(QWidget* parent = nullptr);\n"
                            "  Q_INVOKABLE library_code width() const;\n public Q_SLOTS:\n  void resize(int n);\n Q_SIGNALS:\n  void changed();\n private:\n  Q_DISABLE_COPY(Panel)\n};\nQT_END_NAMESPACE\n";
  CHECK(symbols(panel) == "class Panel\nmethod Panel::width: library_code\nmethod Panel::resize: void\nmethod Panel::changed: void\n");
}

TEST_CASE("macros: a pointer to a function says how it is called") {
  CHECK(definitions("LIB_API int (LIB_CALL *lib_hook)(int n);") == definitions("int (*lib_hook)(int n);"));
  CHECK(symbols("typedef void (LIB_CALL *lib_fn)(int n);\nLIB_API library_code lib_set(lib_fn f);") == symbols("typedef void (*lib_fn)(int n);\nlibrary_code lib_set(lib_fn f);"));
  CHECK(symbols("typedef void (LIB_CALLP lib_fn) (int n);") == symbols("typedef void (lib_fn) (int n);"));
}

TEST_CASE("macros: a type of the file that is written in capitals is not taken for a macro") {
  CHECK(symbols("typedef unsigned long CK_ULONG;\ntypedef CK_ULONG CK_PTR CK_ULONG_PTR;\ntypedef CK_ULONG CK_KIND;") == "alias CK_ULONG\nalias CK_ULONG_PTR\nalias CK_KIND\n");
  // What is a macro in one declaration is one in the others of the file.
  CHECK(symbols("LIB_HOST LIB_WIDE int one();\nLIB_HOST LIB_WIDE VALUE two();") == "function one: int\nfunction two: VALUE\n");
  // Also where a macro is a type: a typedef and a variable cannot be without one.
  CHECK(symbols("typedef unsigned LIB_INT lib_uint;\ntypedef LIB_INT lib_int;") == "alias lib_uint\nalias lib_int\n");
}

TEST_CASE("macros: the class of a method is not taken from its return type") {
  CHECK(symbols("KK_INLINE my::code Ring::fifth() {}") == "method Ring::fifth: my::code\n");
  CHECK(definitions("KK_INLINE my::code Ring::fifth() {}") == "function Ring::fifth\n");
}

TEST_CASE("macros: names in capitals that are types or values stay what they are") {
  CHECK(symbols("BOOL lib_ready(void);") == "function lib_ready: BOOL\n");
  CHECK(symbols("static HANDLE lib_handle(int n);") == "function lib_handle: HANDLE\n");
  CHECK(symbols("const DWORD lib_count(int n);") == "function lib_count: const DWORD\n");
  CHECK(symbols("struct STAT lib_stat(int n);") == "function lib_stat: struct STAT\n");
  CHECK(symbols("unsigned long lib_long(int n);") == "function lib_long: unsigned long\n");
  CHECK(symbols("GL::UINT lib_id(int n);") == "function lib_id: GL::UINT\n");
  CHECK(definitions("struct STAT now;\nHANDLE LIB_HANDLE;\nint WIDTH = 3;\n") == "data now\ndata LIB_HANDLE\ndata WIDTH\n");
  // In the body of a function too.
  const auto f = analysis::analyze_cpp("int area(int depth) {\n  WIDTH * HEIGHT * scaled(depth);\n  return WIDTH * HEIGHT * scaled(depth);\n}\n", false);
  int calls = 0;
  for (const auto& r : f.refs) calls += r.kind == "call" && r.target == "scaled" ? 1 : 0;
  CHECK(calls == 2);
  // A macro may be a loop there, and its arguments may call.
  const auto g = analysis::analyze_cpp("void all() {\n  FOR_EACH(item, items()) add(item);\n}\n", false);
  std::string called;
  for (const auto& r : g.refs) called += r.kind == "call" ? r.target + " " : "";
  CHECK_MESSAGE(called.find("items ") != std::string::npos, called);
  CHECK_MESSAGE(called.find("add ") != std::string::npos, called);
}

TEST_CASE("macros: the declarations of a C header for both languages") {
  const std::string body = "LIB_API library_stream* lib_open(void);\nint LIB_CALL lib_close(library_stream* s);\n";
  const std::string want = "function lib_open: library_stream*\nfunction lib_close: int\n";
  CHECK(symbols("#ifdef __cplusplus\nextern \"C\" {\n#endif\n" + body + "#ifdef __cplusplus\n}\n#endif\n") == want);
  CHECK(symbols("extern \"C\" {\n" + body + "}\n") == want);
  CHECK(symbols("LIB_BEGIN_DECLS\n" + body + "LIB_END_DECLS\n") == want);
}

TEST_CASE("macros: a body that begins in both branches of an #if ends once") {
  // The parser gives up on the first function: the class behind it is found all the same.
  const auto defs = definitions("#ifdef LIB_OLD\nint first(int a) {\n#else\nint first() {\n#endif\n  return 1;\n}\nclass LIB_API Ring {\n  int n;\n};\n");
  CHECK_MESSAGE(defs.find("type Ring\n") != std::string::npos, defs);
}

TEST_CASE("macros: what stands in a comment, a string or a #define is no declaration") {
  const std::string text = "/* LIB_API int old(void); */\n#define LIB_FN LIB_API int hidden(void);\nconst char* kText = \"LIB_API int text(void);\";\nLIB_API int real(void);\n";
  CHECK(symbols(text) == "function real: int\n");
  CHECK(definitions(text).find("macro LIB_FN\n") != std::string::npos);
}

TEST_CASE("macros: LIB_TRY { ... } LIB_CATCH(...) { ... } is a try: the class around it is read whole") {
  const auto calls = [](const std::string& text) {
    std::string out;
    for (const auto& d : analysis::analyze_cpp(text, true).defs) {
      out += d.kind + " " + d.name + " " + std::to_string(d.from) + "-" + std::to_string(d.to) + ":";
      for (const auto& c : d.calls) out += " " + c;
      out += "\n";
    }
    return out;
  };
  const std::string inside = "b1(a);\n    }\n    LIB_CATCH(const Fault& f) {\n      b2(f);\n      LIB_RETHROW\n    }\n    LIB_CATCH(...) {\n      b3();\n    }\n    LIB_CATCH_END\n    b4();\n  }\n";
  const std::string body = "  int set(int a) {\n    LIB_TRY{\n      " + inside + "  template <class T>\n  LIB_INLINE T get() const LIB_NOTHROW { return b5<T>(); }\n};\nint last(int a) { return z1(a); }\n";
  const std::string found = "function K::set 2-15: b1 b2 b3 b4\nfunction K::get 16-17: b5\nfunction last 19-19: z1\n";
  CHECK(calls("class K : public B {\n" + body) == "type K 1-18:\n" + found);
  // Read definition by definition too: an #if cuts its head.
  CHECK(calls("#ifdef A\ntemplate <class T, class U = int>\n#else\ntemplate <class T, class U>\n#endif\nclass K : public B {\n" + body).starts_with("type K 2-23:\nfunction K::set 7-20: b1 b2 b3 b4\nfunction K::get 21-22: b5\n"));
  // With a ";", in one line, and one in the other.
  CHECK(calls("void f() {\n  LIB_TRY { LIB_TRY { b1(); } LIB_CATCH (...) { LIB_RETHROW; } LIB_CATCH_END } LIB_CATCH(...) { b2(); } LIB_CATCH_END;\n}\nint last() { return z1(); }\n") ==
        "function f 1-3: b1 b2\nfunction last 4-4: z1\n");
  // What only looks like it stays what it is.
  CHECK(calls("void f() {\n  LIB_CATCH(x);\n  NEXT_TRY = 1;\n  LIB_RETHROW(x);\n}\nint last() { return z1(); }\n") == "function f 1-5: LIB_CATCH LIB_RETHROW\nfunction last 6-6: z1\n");
  CHECK(calls("void LIB_TRY(int a) { b1(); }\nvoid LIB_CATCH(int a) { b2(); }\n") == "function LIB_TRY 1-1: b1\nfunction LIB_CATCH 2-2: b2\n");
}

TEST_CASE("macros: one that is a statement of its own, without a semicolon, does not end the function") {
  const auto found = [](const std::string& text) {
    std::string out;
    for (const auto& d : analysis::analyze_cpp(text, true).defs) {
      out += d.kind + " " + d.name + " " + std::to_string(d.from) + "-" + std::to_string(d.to) + ":";
      for (const auto& c : d.calls) out += " " + c;
      for (const auto& u : d.uses) out += " " + u;
      out += "\n";
    }
    return out;
  };
  const std::string last = "int last(int a) { return z1(a); }\n";
  const auto f = [&](const std::string& open) {
    return "static int f(int a)\n{\n  int r;\n  Lib_BEGIN_ALLOW_THREADS\n" + open + "  {\n    r = b2(a);\n  }\n  Lib_END_ALLOW_THREADS\n\n  if (r < 0)\n    return b3();\n  if (b4(r) < 0)\n    goto finally;\n"
           "finally:\n  if (r == 0) {\n    b5();\n  }\n  return r;\n}\n" + last;
  };
  CHECK(found(f("")) == "function f 1-19: b2 b3 b4 b5 Lib_BEGIN_ALLOW_THREADS Lib_END_ALLOW_THREADS\nfunction last 20-20: z1\n");
  // An #if that cuts a statement before it, as in socket.socketpair of Python.
  CHECK(found(f("#ifdef A\n  if (a) {\n    r = b1(a);\n  }\n  else\n#endif\n")) == "function f 1-25: b1 b2 b3 b4 b5 Lib_BEGIN_ALLOW_THREADS Lib_END_ALLOW_THREADS\nfunction last 26-26: z1\n");
  // At the end of a block, behind a comment, and where no blank is left for the semicolon.
  CHECK(found("int f(int a) {\n  if (a) {\n    b1();\n    LIB_UNLOCK\n  }\n  LIB_LOCK  // why\n  while (b2()) {\n    b3();\n  }\nLIB_FALL\nreturn b4();\n}\n" + last) == "function f 1-12: b1 b2 b3 b4 LIB_LOCK LIB_UNLOCK\nfunction last 13-13: z1\n");
  // These are values, and a word behind the parameters of a function.
  CHECK(found("enum E {\n  ONLY_ONE\n};\nint t[] = {\n  LIB_ONE\n};\nint f(int a)\n  LIB_NOTHROW\n{\n  return b1();\n}\n") == "type E 1-3: ONLY_ONE\ndata t 4-6: LIB_ONE\nfunction f 7-11: b1\n");
  // A row of a table made by a macro, comma and all: the methods of a module of Python.
  CHECK(found("static Row t[] = {\n  LIB_ROW_ONE\n  {\"a\", LIB_CAST(one),\n        A | B, doc},\n  {\"b\", (Fn)two, A, doc},\n  {NULL, NULL}\n};\nint f() { return b1(); }\n") ==
        "data t 1-7: LIB_CAST A B Fn LIB_ROW_ONE Row doc one two\nfunction f 8-8: b1\n");
}

TEST_CASE("macros: one that stands alone in a class before a block is a head, and none is lost to its semicolon") {
  const auto found = [](const std::string& text) {
    std::string out;
    for (const auto& d : analysis::analyze_cpp(text, true).defs) out += d.kind + " " + d.name + " " + std::to_string(d.from) + "-" + std::to_string(d.to) + ": " + base::join(d.uses, " ") + "\n";
    return out;
  };
  CHECK(found("class T {\n  SETUP\n  {\n    g1();\n  }\n  int f() { return g2(); }\n};\n") == "type T 1-7: SETUP\nfunction T::f 6-6: T\n");
  CHECK(found("template <class T> void f(T a) noexcept {\n  LIB_LOCK\n  {\n    g1();\n  }\n  LIB_UNLOCK\n}\n") == "function f 1-7: LIB_LOCK LIB_UNLOCK\n");
  // Nothing behind the macro is blank: it gives up a blank before it.
  CHECK(found("int f(int a) {\n  g(a);\n  LIB_UNLOCK\n}\n") == "function f 1-4: LIB_UNLOCK\n");
  CHECK(found("static const R u[] {\n  {1, 2},\n  {3, 4}\n  ROW_A\n};\nint f() { return 1; }\n") == "data u 1-5: R ROW_A\nfunction f 6-6: \n");
}

TEST_CASE("macros: blocks that macros begin, one right behind the other, do not cost their class (T-0042)") {
  const auto found = [](const std::string& text) {
    std::string out;
    const auto f = analysis::analyze_cpp(text, true);
    for (const auto& d : f.defs) out += d.kind + " " + d.name + " " + std::to_string(d.from) + "-" + std::to_string(d.to) + ": " + base::join(d.calls, " ") + "\n";
    for (const auto& r : f.refs) out += r.target + ":" + std::to_string(r.line) + " ";
    return out;
  };
  const std::string a = "  LIB_A {\n    g1();\n  }\n", b = "  LIB_B\n  {\n    if (x) g2();\n  }\n", c = "  LIB_C { int y = g3(1); }\n", f = "  int f() { return g4(); }\n", last = "int last() { return z1(); }\n";
  CHECK(found("class T {\n" + a + b + c + f + "};\n" + last) == "type T 1-11: g1 g2 g3\nfunction T::f 10-10: g4\nfunction last 12-12: z1\ng1:3 g2:7 g3:9 g4:10 z1:12 ");
  CHECK(found("class T {\n" + f + a + b + "};\n" + last) == "type T 1-10: g1 g2\nfunction T::f 2-2: g4\nfunction last 11-11: z1\ng4:2 g1:4 g2:8 z1:11 ");
  CHECK(found("namespace n {\n" + a + b + f + "}\n" + last) == "function f 9-9: g4\nfunction last 11-11: z1\ng1:3 g2:7 g4:9 z1:11 ");
  // Nor do they with a member between them that has no type: a constructor, a destructor, a macro.
  for (const std::string member : {"T() { h1(); }", "T() : a(h1()) {}", "~T() { h1(); }", "LIB_D(x) { h1(); }", "LIB_D(h1());", "LIB_D;", "T();", "~T();", "template <class U> void k() { h1(); }"}) {
    CAPTURE(member);
    const auto f1 = found("class T {\n" + a + "  " + member + "\n" + b + f + c + "};\n" + last);
    CHECK(f1.starts_with("type T 1-12: g1 g2 g3\n"));
    CHECK(base::contains(f1, "function T::f 10-10: g4\nfunction last 13-13: z1\n"));
    CHECK(base::contains(f1, "g1:3 "));
    CHECK(base::contains(f1, "g2:8 g4:10 g3:11 z1:13 "));
  }
  CHECK(symbols("class T {\n" + a + "  ~T() {}\n" + b + f + "};\n") == "class T\nmethod T::f: int\n");
  // The class uses the macro, and is another one with another macro.
  const auto one = analysis::analyze_cpp("class T {\n" + a + b + "};\n", true).defs, other = analysis::analyze_cpp("class T {\n" + a + c + "};\n", true).defs;
  const auto again = analysis::analyze_cpp("class T {\n" + a + "  LIB_X {\n    if (x) g2();\n  }\n};\n", true).defs;
  CHECK(base::join(one.at(0).uses, " ") == "LIB_A LIB_B x");
  CHECK(base::join(other.at(0).uses, " ") == "LIB_A LIB_C");
  CHECK(one.at(0).hash != again.at(0).hash);
  CHECK(found("struct T {\n  END { g1(); }\n  ~T() {}\n  NEW { g2(); }\n  int f() { return $0(); }\n};\n").starts_with("type T 1-6: "));
  CHECK(found("template <class T> requires C<T> && (N<T> > 1)\nclass T {\n" + a + b + f + "};\n" + last).starts_with("type T 1-11: g1 g2\nfunction T::f 10-10: g4\nfunction last 12-12: z1\n"));
  // With an #if between them each is there once in a text, and a word behind the body of a method begins nothing.
  CHECK(found("class T {\n" + a + "#ifdef X\n" + b + "#endif\n" + f + "};\n" + last) == "type T 1-12: g1 g2\nfunction T::f 11-11: g4\nfunction last 13-13: z1\ng1:3 g2:8 g4:11 z1:13 ");
}

// int __cdecl f(int a); is no declaration to the parser, and it may take the next ones with it: wine/exception.h (T-0041).
TEST_CASE("macros: how a function is called on Windows says nothing of it, and costs neither it nor what follows") {
  for (const std::string word : {"__cdecl", "__stdcall", "__fastcall", "__thiscall", "__vectorcall", "__clrcall"}) {
    CAPTURE(word);
    CHECK(symbols("extern int " + word + " lib_close(library_stream *s);\nint last(void);\n") == "function lib_close: int\nfunction last: int\n");
    CHECK(symbols("library_stream *" + word + " lib_open(void) { return 0; }\nint last(void);\n") == "function lib_open: library_stream *\nfunction last: int\n");
  }
  CHECK(definitions("extern int __cdecl __attribute__ ((__nothrow__,__returns_twice__)) set( R *buf,\n   E *frame );\nextern void LIB_NORETURN __cdecl jump( R *buf, int n );\n#define __TRY \\\n    do { F f; \\\n      do {\n"
                    "static inline E *push( E *frame )\n{\n#ifdef A\n    return g1();\n#else\n    return g2();\n#endif\n}\n") == "declaration set\ndeclaration jump\nmacro __TRY\nfunction push\n");
  CHECK(definitions("typedef int (__stdcall *hook)(int);\nstruct R { int (__cdecl *f)(int); };\nvoid __stdcall run(int (__cdecl *f)(int));\n") == "type hook\ntype R\ndeclaration run\n");
  // Behind the star too, where a function gives back another one: what follows it was lost. And as a parameter it is no name.
  for (const std::string word : {"__cdecl", "WINAPI"}) {
    CAPTURE(word);
    CHECK(definitions("int (*" + word + " f5(void))(int) { return g(1); }\nint f6(int a) { return g(a); }\nstruct R { int a; };\n").ends_with("function f6\ntype R\n"));
  }
  CHECK(symbols("void f(int __cdecl (*cb)(int), void (__stdcall *)(int));\n").starts_with("function f: void\n"));
  CHECK(definitions("void f() {\n  typedef int (__stdcall *F)(int);\n  F a = (int (__stdcall *)(int))p;\n}\nint last() { return 1; }\n") == "function f\nfunction last\n");
}

TEST_CASE("macros: one that is a statement of its own is one in every function, whatever its head says of classes") {
  const std::string body = " {\n  LIB_LOCK\n  if (a) g1(a);\n  LIB_BEGIN\n  return h1(a);\n}\n";
  const auto calls = [](const std::string& text) {
    std::string out;
    for (const auto& r : analysis::analyze_cpp(text, true).refs) out += r.target + ":" + std::to_string(r.line) + " ";
    return out;
  };
  for (const std::string head : {"int f(const struct R *r) const", "struct R f(int a) const noexcept", "union U f(int a) &", "[[nodiscard]] struct R f(int a) const", "struct R K::operator()(int a) const", "struct R operator+(int a) const",
                                 "int f(enum E e, class R &r) noexcept", "int f(struct R *r) LIB_NX", "auto f(struct R *r) -> int", "template <template <class> class U> int f(U<int> a) const",
                                 "template <class T = struct Q> int f(T a) const", "K::operator struct R() const", "struct R f(int a)", "struct R LIB_NAME(int a)", "LIB_API(x) struct R f(int a) const"}) {
    CAPTURE(head);
    CHECK(calls(head + body) == "g1:3 h1:5 ");
  }
  CHECK(calls("struct K { struct R f(int a) const" + body + "};\n") == "g1:3 h1:5 ");
  CHECK(calls("int f(int a) {\n  switch (a) {\n  case sizeof(struct R): {\n    LIB_LOCK\n    if (a) g1(a);\n  }\n  }\n}\n") == "g1:5 ");
  // A lambda is no list of values, whatever stands before it.
  CHECK(calls("task f() {\n  co_return [&] {\n    LIB_LOCK\n    if (a) g1(a);\n    LIB_UNLOCK\n  };\n}\n") == "g1:4 ");
  CHECK(calls("int f(int a) {\n  const bool x = a and [] {\n    LIB_LOCK\n    if (a) g1(a);\n    return h1(a);\n  }();\n}\n") == "g1:4 h1:5 ");
  // And these are classes.
  for (const std::string head : {"struct K __attribute__((packed))", "struct K __attribute__((aligned(8), packed)) : B", "class K : LIB_BASE(A)", "class K : public LIB_BASE(A), LIB_BASE2((A, B)), C<D(E)>", "class LIB_API(x) K",
                                 "struct alignas(8) K", "class K final : public B<struct R>", "struct __attribute__((packed)) K", "struct K : decltype(h1())"}) {
    CAPTURE(head);
    const auto found = [&](const std::string& member) {
      std::string out;
      for (const auto& d : analysis::analyze_cpp(head + " {\n" + member + "  int f() { return g2(); }\n};\nint last() { return z1(); }\n", true).defs) out += d.kind + " " + d.name + " " + std::to_string(d.from) + "-" + std::to_string(d.to) + "|";
      return out;
    };
    CHECK(found("  LIB_X\n  {\n    g1();\n  }\n") == "type K 1-7|function K::f 6-6|function last 8-8|");
    CHECK(found("  int a;\n") == "type K 1-4|function K::f 3-3|function last 5-5|");
  }
  CHECK(symbols("struct R __attribute__((cold)) *f(int a) { return 0; }\nstruct K __attribute__((aligned(8))) k = {1};\nint last();\n") == "function f: struct R __attribute__((cold)) *\nfunction last: int\n");
}

// The head of a function as C had it before 1989; the parser knew it with a __cdecl only.
TEST_CASE("macros: the types of the parameters may stand between the head of a function and its body") {
  for (const std::string head : {"int f(a) int a;", "int f(a)\nint a;", "int __cdecl f(a) int a;", "static int f(a, b) int a; struct R *b;", "f(a, b) char **a, (*b)();", "LIB_API LIB_T f(a) LIB_T a;", "int *f(a) register const unsigned char a[];"}) {
    CAPTURE(head);
    const auto f = analysis::analyze_cpp(head + " {\n  int c = g1(a);\n  return g2(c);\n}\nint last() { return z1(); }\n", true);
    REQUIRE(f.defs.size() == 2);
    CHECK(f.defs[0].name == "f");
    CHECK(f.defs[0].kind == "function");
    CHECK(base::join(f.defs[0].calls, " ") == "g1 g2");
    CHECK(f.defs[1].name == "last");
  }
  CHECK(definitions("LIB_A(a) int b;\nint c;\nstruct R { int a; };\nint f(T);\nint g(T) noexcept;\nint d;\n") == "data b\ndata c\ntype R\ndeclaration f\ndeclaration g\ndata d\n");
}

// The names between the brackets are its parameters, with the types that stand behind them.
TEST_CASE("macros: the parameters of a function with an old head are its own names") {
  const auto one = [](const std::string& code) {
    const auto f = analysis::analyze_cpp(code + "\n", true);
    REQUIRE(f.defs.size() == 1);
    std::string out = f.defs[0].kind + ": " + base::join(f.defs[0].calls, " ") + " | " + base::join(f.defs[0].uses, " ") + " | " + base::join(f.defs[0].writes, " ");
    for (const auto& s : f.symbols) out += " | " + nlohmann::json::parse(s.signature)["params"].dump();
    for (const auto& r : f.refs) out += " " + r.target;
    return out;
  };
  CHECK(one("int f(a, b) int a; char *b; { a = 1; b[0] = 2; return g(a, b); }") == R"(function: g |  |  | [["int","a"],["char *","b"]] g)");
  CHECK(one("int f(cb, n) int (*cb)(); int n; { return cb(n); }") == R"-(function:  |  |  | [["int (*)()","cb"],["int","n"]])-");
  CHECK(one("int f(a) struct s *a; { return h(a->x); }") == R"(function: h | s |  | [["struct s *","a"]] h)");
  CHECK(one("int f(a, b, c) int a, *b; { c = a; return b(c); }") == R"(function:  |  |  | [["int","a"],["int *","b"],["int","c"]])");
  // Another type is another function.
  const auto hash = [](const std::string& code) { return analysis::analyze_cpp(code, true).defs.at(0).hash; };
  CHECK(hash("int f(a) int a; { return g(a); }\n") != hash("int f(a) long a; { return g(a); }\n"));
  CHECK(hash("int f(a)\nint a;\n{ return g(a); }\n") == hash("int f(a) int a; { return g(a); }\n"));
}

TEST_CASE("macros: thousands of prototypes with a word behind them are read in a moment") {
  std::string code;
  for (int i = 0; i < 12000; ++i) code += "extern int f" + std::to_string(i) + "(void) LIB_X;\n";
  const auto begin = std::chrono::steady_clock::now();
  CHECK(analysis::analyze_cpp(code, true).defs.size() == 12000);
  CHECK(std::chrono::steady_clock::now() - begin < std::chrono::seconds(20));  // it took a minute
}

TEST_CASE("macros: a __stdcall before T::* says that it is a pointer to a member") {
  const std::string last = "int last(int a) { return g(a); }\n";
  CHECK(definitions("int a1(int (__stdcall T::*)(int)) { return g(1); }\n" + last) == "function a1\nfunction last\n");
  CHECK(definitions("int a2(R (__stdcall T::*)(int));\n" + last) == "declaration a2\nfunction last\n");
  CHECK(definitions("int (__stdcall T::*a3)() = &T::f;\n" + last) == "data a3\nfunction last\n");
  CHECK(definitions("int a4(R (__stdcall n::T<int>::*)(int)) { return g(1); }\n" + last) == "function a4\nfunction last\n");
  CHECK_FALSE(base::contains(definitions("typedef int (__stdcall T::*a5)();\n" + last), "type T\n"));
  const auto f = analysis::analyze_cpp("int f(int (__cdecl *)(struct s *));\n", true);
  REQUIRE(f.symbols.size() == 1);
  CHECK(nlohmann::json::parse(f.symbols[0].signature)["params"].dump() == R"-([["int ( *)(struct s *)",""]])-");
}

// lua.h says all it has so: none of its 98 functions was found.
TEST_CASE("macros: a function keeps its name in brackets") {
  CHECK(definitions("LIB_API int (f1) (struct s *a);\nLIB_API const char *(f2) (int a, int b);\nextern int (f3)(int);\nLIB_API LIB_T (f4) (int);\nint (f5)(int a) { return g(a); }\nR (f6)(int a) { return g(a); }\nint (f7)(a) int a; { return g(a); }\n") ==
        "declaration f1\ndeclaration f2\ndeclaration f3\ndeclaration f4\nfunction f5\nfunction f6\nfunction f7\n");
  CHECK(definitions("struct S {\n  int (f1)(int a) { return g(a); }\n  int (f2)(int);\n  int (*f3)(int);\n};\nint (S::f2)(int a) { return h(a); }\n") == "type S\nfunction S::f1\ndeclaration S::f2\nfunction S::f2\n");
  CHECK(definitions("int (*a1)(int);\nint (T::*a2)(int) = 0;\nint T::*a3 = 0;\nint (*a4[2])(int);\n") == "data a1\ndata a2\ndata a3\ndata a4\n");
  const auto f = analysis::analyze_cpp("LIB_API int (f1) (struct s *a);\nint (*f2(int a))(char) { return g(a); }\nvoid f3(int T::*a, int (T::*b)(int)) { h(a, b); }\n", true);
  REQUIRE(f.symbols.size() == 3);
  CHECK(nlohmann::json::parse(f.symbols[0].signature).dump() == R"-({"const":false,"noexcept":false,"params":[["struct s *","a"]],"ret":"int"})-");
  CHECK(f.symbols[1].name == "f2");
  CHECK(nlohmann::json::parse(f.symbols[1].signature).dump() == R"-({"const":false,"noexcept":false,"params":[["int","a"]],"ret":"int (*)(char)"})-");
  CHECK(nlohmann::json::parse(f.symbols[2].signature)["params"].dump() == R"-([["int T::*","a"],["int (T::*)(int)","b"]])-");
  CHECK(base::join(f.defs.at(2).uses, " ") == "T");
}

TEST_CASE("macros: a type named like a try, and a function named like a catch, keep their names") {
  const auto f = analysis::analyze_cpp("enum LIB_TRY { A }\nLIB_CATCH(int a) { return g1(a); }\nint last() { return 1; }\n", true);
  for (const auto& d : f.defs) {
    CAPTURE(d.name);
    CHECK((d.name != "try" && d.name != "catch"));
  }
}

// The parser takes the blanks behind the name together with the end of the line, and the next line for the value.
TEST_CASE("macros: a #define without a value does not take the next line, whatever blanks and comments end its own") {
  const std::string next = "int f(int a) { return b1(a); }\nint last() { return z1(); }\n";
  const auto found = [&](const std::string& line) {
    const auto f = analysis::analyze_cpp(line + next, true);
    std::string out;
    for (const auto& d : f.defs) out += d.kind + " " + d.name + " " + std::to_string(d.from) + "-" + std::to_string(d.to) + " ";
    return out + std::to_string(f.symbols.size());
  };
  for (const std::string line : {"#define NO_TTY // Can't use stdout\n", "#define NO_TTY \n", "#define NO_TTY\t \r\n", "  #  define NO_TTY(a, b)  \n", "#define NO_TTY /* a */  \n", "#define NO_TTY  // a */\n", "#define NO_TTY \f\n", "#define NO_TTY\v \n", "#define NO$TTY \n", "#define NO_\xd0\x96 \n"}) {
    CAPTURE(line);
    CHECK(found(line) == "function f 2-2 function last 3-3 2");
  }
  for (const std::string line : {"#define NO_TTY \\\n\n", "#define NO_TTY(a)  \\\r\n  \r\n", "#define NO_TTY /* a\n b */  \n", "#define NO_TTY  \n\n"}) {
    CAPTURE(line);
    CHECK(found(line) == "function f 3-3 function last 4-4 2");
  }
  CHECK(found("#define TTY 1 /* a */  \n") == "macro TTY 1-1 function f 2-2 function last 3-3 2");
  CHECK(found("#define TTY \\\n  c2()  \n") == "macro TTY 1-2 function f 3-3 function last 4-4 2");
  CHECK(analysis::analyze_cpp("#ifndef G\n#ifdef D\nint f1(int a);\n#else\n#define NO_TTY // Can't use stdout\n#endif\nint f2(int a);\nenum E {\n  A = 1,\n#ifdef O\n  B = A,\n#endif\n};\n#endif\n", true).symbols.size() == 3);
}
