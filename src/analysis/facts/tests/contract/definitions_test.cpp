// The definitions of a file with their ends and hashes: what the parts of a block are made of (docs/adr/0095).
#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/cpp_facts.hpp"
#include "kk/analysis/lexical.hpp"
#include "kk/analysis/tags.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"

using namespace kk;

namespace {

std::vector<const analysis::DefFact*> all(const analysis::FileFacts& f, std::string_view name) {
  std::vector<const analysis::DefFact*> out;
  for (const auto& d : f.defs) {
    if (d.name == name) out.push_back(&d);
  }
  return out;
}

const analysis::DefFact& def(const analysis::FileFacts& f, std::string_view name) {
  const auto found = all(f, name);
  std::string names;
  for (const auto& d : f.defs) names += d.name + " ";
  REQUIRE_MESSAGE(found.size() == 1, std::string(name) << " among: " << names);
  return *found[0];
}

bool uses(const analysis::DefFact& d, std::string_view name) { return std::ranges::find(d.uses, name) != d.uses.end(); }

analysis::FileFacts lexical(const char* lang, std::string_view text, std::string_view file) {
  return analysis::analyze_lexical(*project::language_by_id(lang), text, false, file);
}

analysis::FileFacts tags(const char* lang, std::string_view text, std::string_view file) {
  auto f = analysis::analyze_tags(*project::language_by_id(lang), text, false, file);
  REQUIRE(f);
  return *f;
}

}  // namespace

TEST_CASE("definitions: C++ functions, methods, constructors, operators, templates with their first and last line") {
  const auto f = analysis::analyze_cpp(R"(#include <string>
namespace kk {
namespace {
int helper(int a) {
  return a + 1;
}
}  // namespace

Ring::Ring(int n) : size_(n), data_{0} {
  fill();
}
Ring::~Ring() { clear(); }

template <class T>
T Ring::pop(int n) const {
  return T{n};
}

bool operator<(const Ring& a, const Ring& b) { return a.size_ < b.size_; }
Ring::operator bool() const { return size_ > 0; }

static int twice(int a) { return helper(helper(a)); }
}  // namespace kk
)",
                                       false);
  CHECK(def(f, "helper").kind == "function");
  CHECK(def(f, "helper").from == 4);
  CHECK(def(f, "helper").to == 6);
  CHECK(def(f, "Ring::Ring").from == 9);
  CHECK(def(f, "Ring::Ring").to == 11);
  CHECK(def(f, "Ring::~Ring").from == 12);
  CHECK(def(f, "Ring::pop").from == 14);  // with its template line
  CHECK(def(f, "Ring::pop").to == 17);
  CHECK(def(f, "operator<").to == 19);
  CHECK(def(f, "Ring::operator bool").from == 20);
  CHECK(def(f, "twice").from == 22);
}

TEST_CASE("definitions: a class holds its data, its methods stand for themselves") {
  const std::string before = R"(#pragma once
class Ring {
 public:
  explicit Ring(int n);
  int pop();                                   // declared here, defined elsewhere
  [[nodiscard]] int size() const { return size_; }
  struct Slot { int at = 0; };
 private:
  int size_ = 0;
};
enum class Mode { Fast, Safe };
enum Color { Red, Green };
using Rings = std::vector<Ring>;
typedef struct { int x; } Point;
struct Forward;
int free_one(int a);
constexpr int kLimit = 10;
extern int counter;
#define TWICE(x) ((x) * 2)
)";
  const auto f = analysis::analyze_cpp(before, true);
  CHECK(def(f, "Ring").kind == "type");
  CHECK(def(f, "Ring").from == 2);
  CHECK(def(f, "Ring").to == 10);
  CHECK(def(f, "Ring::pop").kind == "declaration");
  CHECK(def(f, "Ring::size").kind == "function");
  CHECK(def(f, "Ring::Slot").kind == "type");
  CHECK(def(f, "Mode").kind == "type");
  CHECK(def(f, "Color").also == std::vector<std::string>{"Red", "Green"});  // C writes Red, never Color
  CHECK(def(f, "Mode").also.empty());
  CHECK(def(f, "Rings").kind == "type");
  CHECK(def(f, "Point").kind == "type");
  CHECK(all(f, "Forward").empty());
  CHECK(def(f, "free_one").kind == "declaration");
  CHECK(def(f, "kLimit").kind == "data");
  CHECK(def(f, "counter").kind == "data");
  CHECK(def(f, "TWICE").kind == "macro");

  auto changed = [&](const std::string& from, const std::string& to) {
    auto text = before;
    REQUIRE(text.find(from) != std::string::npos);
    text.replace(text.find(from), from.size(), to);
    const auto g = analysis::analyze_cpp(text, true);
    std::vector<std::string> out;
    for (const auto& d : f.defs) {
      const auto same = all(g, d.name);
      if (same.empty() || same[0]->hash != d.hash) out.push_back(d.name);
    }
    for (const auto& d : g.defs) {
      if (all(f, d.name).empty()) out.push_back("+" + d.name);
    }
    if (f.rest != g.rest) out.push_back("rest");
    return out;
  };
  using Names = std::vector<std::string>;
  CHECK(changed("int size_ = 0;", "int size_ = 1;") == Names{"Ring"});
  CHECK(changed("return size_;", "return size_ + 1;") == Names{"Ring::size"});
  CHECK(changed("int pop();", "int pop(int n);") == Names{"Ring::pop"});
  CHECK(changed("  int pop(); ", "  int pop();\n  int peek(); ") == Names{"+Ring::peek"});
  CHECK(changed("kLimit = 10", "kLimit = 11") == Names{"kLimit"});
  CHECK(changed("(x) * 2", "(x) * 3") == Names{"TWICE"});
  CHECK(changed("// declared here, defined elsewhere", "") == Names{});
  CHECK(changed("#pragma once\n", "#pragma once\n#include <vector>\n") == Names{});
  CHECK(changed("struct Forward;", "struct Other;") == Names{});
  CHECK(changed("extern int counter;", "extern int counter;\nstatic_assert(kLimit > 1);") == Names{"rest"});
}

// The parser takes a class it does not follow to its end for the type of the next function too: boost::container::dtl::flat_tree.
TEST_CASE("definitions: a class that stands where a function says its type is a class with its methods") {
  const auto f = analysis::analyze_cpp("struct Ring {\n  int size;\n  int pop() { return next(); }\n} ring(int n) {\n  return make(n);\n}\nint last() { return ring(1).pop(); }\n", true);
  CHECK(def(f, "Ring").kind == "type");
  CHECK(def(f, "Ring").to == 4);
  CHECK(def(f, "Ring::pop").calls == std::vector<std::string>{"next"});
  CHECK(def(f, "ring").calls == std::vector<std::string>{"make"});
  CHECK(uses(def(f, "ring"), "Ring"));
  std::string symbols;
  for (const auto& s : f.symbols) symbols += s.kind + " " + s.name + ":" + std::to_string(s.line) + " ";
  CHECK(symbols == "struct Ring:1 method pop:3 function ring:1 function last:7 ");
  CHECK(std::ranges::count(f.refs, "next", &analysis::RefFact::target) == 1);
}

// A word of C++ as a name of C: nothing around it is a function to the parser, and everything behind it stands in what it did not follow.
TEST_CASE("definitions: what stands behind code the parser did not follow has its symbols too") {
  const auto f = analysis::analyze_cpp(R"(static int cast_map(Cursor* self)
{
    for (i = 0; i < count(self->st); i++) {
        if (!converter && self->types & DECLTYPES) {
            if (decltype) {
                for (pos = decltype;;pos++) {
                    if (*pos == ' ' || *pos == 'x' || *pos == 0) {
                        converter = get(state, decltype, pos - decltype);
                        if (!converter && failed()) {
                            return -1;
                        }
                        break;
                    }
                }
            }
        }
        if (!converter) {
            converter = None;
        }
        if (append(self->map, converter) != 0) {
            clear(self->map);
            return -1;
        }
    }
    return 0;
}
int last(void)
{
  return make(1);
}
)", false);
  CHECK(def(f, "last").calls == std::vector<std::string>{"make"});
  CHECK(std::ranges::count_if(f.symbols, [](const auto& s) { return s.name == "last" && s.kind == "function" && s.line == 27; }) == 1);
  CHECK(std::ranges::count(f.refs, "make", &analysis::RefFact::target) == 1);
}

TEST_CASE("definitions: the header of a C library with its export macro and comments inside of macros") {
  const std::string text = R"(#if defined (__cplusplus)
extern "C" {
#endif
LIB_API unsigned lib_is_error(size_t r);
LIB_API library_stream* lib_open(void);
#define LIB_BOUND(size_max) ((size_max) + (size < 8 ? kMargin /* from 64 "to 0 */ : kNone))  /* a formula */
LIB_API size_t lib_bound(size_t n);
#define LIB_NAME "src/*.c" /* why */ \
  LIB_REST
LIB_API int lib_close(library_stream* s);
#define LIB_SITE "http://example.org/" LIB_PAGE  // the table of prices
#define LIB_MANY 1'000 /* one
                          two */ + kSome
LIB_API library_code lib_get_code(size_t r);
LIB_STATIC library_status lib_reload(library_stream* s) { return s->status; }
extern LIB_API library_code lib_last_code;
#if defined (__cplusplus)
}
#endif
)";
  const auto f = analysis::analyze_cpp(text, true);
  for (const char* name : {"lib_is_error", "lib_get_code", "lib_open", "lib_bound", "lib_close"}) CHECK(def(f, name).kind == "declaration");
  CHECK(uses(def(f, "lib_get_code"), "library_code"));  // the parser makes library_code::lib_get_code of it
  CHECK(uses(def(f, "lib_open"), "library_stream"));
  CHECK(def(f, "lib_reload").kind == "function");
  CHECK(def(f, "lib_last_code").kind == "data");
  CHECK(def(f, "lib_bound").from == 7);
  CHECK(def(f, "LIB_BOUND").kind == "macro");
  CHECK(def(f, "LIB_BOUND").to == 6);
  CHECK(uses(def(f, "LIB_BOUND"), "kNone"));
  CHECK(uses(def(f, "LIB_BOUND"), "size"));  // a piece of the name of its parameter is no parameter
  CHECK_FALSE(uses(def(f, "LIB_BOUND"), "size_max"));
  CHECK_FALSE(uses(def(f, "LIB_BOUND"), "from"));
  CHECK(uses(def(f, "LIB_NAME"), "LIB_REST"));
  CHECK(def(f, "LIB_NAME").to == 9);
  CHECK(def(f, "LIB_SITE").uses == std::vector<std::string>{"LIB_PAGE"});
  CHECK(uses(def(f, "LIB_MANY"), "kSome"));
  CHECK(def(f, "LIB_MANY").to == 13);
  CHECK(all(f, "LIB_API").empty());
  auto other = [&](const std::string& from, const std::string& to) {
    auto t = text;
    REQUIRE(t.find(from) != std::string::npos);
    t.replace(t.find(from), from.size(), to);
    return analysis::analyze_cpp(t, true);
  };
  CHECK(def(other("from 64", "from 32"), "LIB_BOUND").hash == def(f, "LIB_BOUND").hash);
  CHECK(def(other("kNone", "kOther"), "LIB_BOUND").hash != def(f, "LIB_BOUND").hash);
  CHECK(def(other("of prices", "of costs"), "LIB_SITE").hash == def(f, "LIB_SITE").hash);
  CHECK(def(other("src/*.c", "src/*.h"), "LIB_NAME").hash != def(f, "LIB_NAME").hash);
}

TEST_CASE("definitions: an export macro before a return type with a namespace") {
  const auto f = analysis::analyze_cpp(R"(namespace kk {
KK_API std::string long_named_function(int a);
KK_API std::vector<library_code> other_function(int a);
KK_API base::library_stream* third_function(int a) { return nullptr; }
KK_API void Ring::fourth_function() {}
}
)",
                                       true);
  for (const char* name : {"long_named_function", "other_function"}) CHECK(def(f, name).kind == "declaration");
  for (const char* name : {"third_function", "Ring::fourth_function"}) CHECK(def(f, name).kind == "function");
}

TEST_CASE("definitions: a hash follows the code, not its layout, its comments or its own name") {
  auto hash = [](const std::string& text, const std::string& name = "f") { return def(analysis::analyze_cpp(text, false), name).hash; };
  const auto one = hash("int f(int a) {\n  return a + f(1);\n}\n");
  CHECK(one.size() == 16);
  CHECK(hash("int f( int a )\n{\n  // why\n  return a+f(1); /* so */\n}\n") == one);
  CHECK(hash("int g(int a) {\n  return a + g(1);\n}\n", "g") == one);  // a rename moves the formula along
  CHECK(hash("int f(int a) {\n  return a - f(1);\n}\n") != one);
  CHECK(hash("int f(int b) {\n  return b + f(1);\n}\n") != one);
  CHECK(hash("const char* f() { return \"a b\"; }\n") != hash("const char* f() { return \"ab\"; }\n"));
}

TEST_CASE("definitions: a type without a name belongs to the loose code of its file") {
  const auto rest = [](const std::string& text) { return analysis::analyze_cpp(text, false).rest; };
  const auto one = rest("static union {\n  int whole;\n  float part;\n};\nint f() { return whole; }\n");
  CHECK_FALSE(one.empty());
  CHECK(one == rest("static union { int whole; float part; };\nint f() { return whole + 1; }\n"));
  CHECK(one != rest("static union {\n  int whole;\n  double part;\n};\nint f() { return whole; }\n"));
  CHECK(rest("int f() { return 1; }\n") != one);
  const auto named = analysis::analyze_cpp("static struct Table {\n  int size;\n};\n", false);
  CHECK(def(named, "Table").kind == "type");
  CHECK(named.rest.empty());
}

TEST_CASE("definitions: what a function uses beside its calls, without its own names and std") {
  const auto f = analysis::analyze_cpp(R"(
std::string f(const Schema& s, int count) {
  std::vector<Block> found;
  for (const auto& b : s.blocks) {
    if (b.kind == LinkKind::Use && count < kLimit) found.push_back(b);
  }
  auto [first, second] = halves(count);
  int local = first + second;
  return base::join(names(found), kSeparator) + TWICE(local);
}
)",
                                       false);
  const auto& d = def(f, "f");
  CHECK(uses(d, "Schema"));
  CHECK(uses(d, "Block"));
  CHECK(uses(d, "LinkKind"));
  CHECK(uses(d, "kLimit"));
  CHECK(uses(d, "kSeparator"));
  CHECK_FALSE(uses(d, "count"));
  CHECK_FALSE(uses(d, "found"));
  CHECK_FALSE(uses(d, "local"));
  CHECK_FALSE(uses(d, "first"));
  CHECK_FALSE(uses(d, "b"));
  CHECK_FALSE(uses(d, "std"));
  CHECK_FALSE(uses(d, "vector"));
  CHECK_FALSE(uses(d, "f"));
  CHECK_FALSE(uses(d, "join"));  // a call is a call
  auto calls = [&](std::string_view name) { return std::ranges::find(d.calls, name) != d.calls.end(); };
  CHECK(calls(".push_back"));  // on some object: whose method it is, the name does not say
  CHECK(calls("names"));
  CHECK(calls("base::join"));
  CHECK(calls("TWICE"));
}

TEST_CASE("definitions: variables of the environment and files that several blocks may share") {
  const auto f = analysis::analyze_cpp(R"(
int f() {
  const char* v = std::getenv("ZSTD_NBTHREADS");
  auto state = read("state/approvals.json");
  auto ext = has_extension(".json");
  auto url = "https://example.org/x.json";
  return v ? 1 : 0;
}
)",
                                       false);
  CHECK(def(f, "f").flows == std::vector<std::string>{"env:ZSTD_NBTHREADS", "file:state/approvals.json"});
  const auto py = lexical("python", "def f():\n    return os.environ.get('HOME_DIR'), open(\"conf/app.toml\")\n", "a.py");
  CHECK(def(py, "f").flows == std::vector<std::string>{"env:HOME_DIR", "file:conf/app.toml"});
  const auto ts = tags("typescript", "export function f() { return process.env.API_URL; }\n", "a.ts");
  CHECK(def(ts, "f").flows == std::vector<std::string>{"env:API_URL"});
}

TEST_CASE("definitions: Python functions and methods, where the layout is code") {
  const std::string text = "import os\n\nLIMIT = 3\n\ndef add(a, b):\n    # sum\n    return a + b\n\nclass Ring:\n    size = 0\n\n    def pop(self, n):\n        for i in range(n):\n            step()\n        return LIMIT\n\n\nadd(1, 2)\n";
  const auto f = lexical("python", text, "ring.py");
  CHECK(def(f, "add").from == 5);
  CHECK(def(f, "add").to == 7);
  CHECK(def(f, "Ring").kind == "type");
  CHECK(def(f, "Ring.pop").kind == "function");
  CHECK(def(f, "Ring.pop").from == 12);
  CHECK(def(f, "Ring.pop").to == 15);
  CHECK(uses(def(f, "Ring.pop"), "LIMIT"));
  auto hash = [&](std::string from, std::string to, const char* name) {
    auto t = text;
    REQUIRE(t.find(from) != std::string::npos);
    t.replace(t.find(from), from.size(), to);
    const auto g = lexical("python", t, "ring.py");
    return std::pair(def(g, name).hash == def(f, name).hash, g.rest == f.rest);
  };
  CHECK(hash("    # sum\n", "", "add") == std::pair(true, true));
  CHECK(hash("a + b", "a - b", "add") == std::pair(false, true));
  CHECK(hash("        return LIMIT", "            return LIMIT", "Ring.pop") == std::pair(false, true));  // now inside the loop
  CHECK(hash("            step()", "            step() ", "Ring.pop") == std::pair(true, true));
  CHECK(hash("return LIMIT", "return 0", "Ring") == std::pair(true, true));  // a method is no part of the class's own hash
  CHECK(hash("size = 0", "size = 1", "Ring") == std::pair(false, true));
  CHECK(hash("add(1, 2)", "add(2, 2)", "add") == std::pair(true, false));
  CHECK(hash("import os\n", "import os\nimport re\n", "add") == std::pair(true, true));
}

TEST_CASE("definitions: TypeScript, Rust, Java and JavaScript") {
  const auto ts = tags("typescript", "import { x } from './x';\n\nexport class Ring {\n  size = 0;\n  pop(n: number): number {\n    return this.size - LIMIT;\n  }\n}\nexport const add = (a: number) => {\n  return a + 1;\n};\ninterface Slot { at: number }\n", "ring.ts");
  CHECK(def(ts, "Ring").kind == "type");
  CHECK(def(ts, "Ring").to == 8);
  CHECK(def(ts, "Ring.pop").from == 5);
  CHECK(def(ts, "Ring.pop").to == 7);
  CHECK(uses(def(ts, "Ring.pop"), "LIMIT"));
  CHECK(def(ts, "add").from == 9);
  CHECK(def(ts, "add").to == 11);
  const auto rs = tags("rust", "use std::fmt;\nconst LIMIT: usize = 3;\nstruct Ring { size: usize }\nimpl Ring {\n    fn pop(&mut self) -> usize {\n        self.size - LIMIT\n    }\n}\n", "ring.rs");
  CHECK(def(rs, "LIMIT").kind == "data");
  CHECK(def(rs, "Ring").kind == "type");
  CHECK(def(rs, "Ring::pop").from == 5);
  CHECK(def(rs, "Ring::pop").to == 7);
  const auto java = tags("java", "import java.util.List;\nclass Ring {\n  int size = 0;\n  int pop() {\n    return size;\n  }\n}\n", "Ring.java");
  CHECK(def(java, "Ring.pop").from == 4);
  CHECK(def(java, "Ring.pop").to == 6);
  const auto js = lexical("javascript", "export function add(a, b) {\n  return a + b; // sum\n}\nclass Ring {\n  pop() {\n    return 1;\n  }\n}\n", "ring.js");
  CHECK(def(js, "add").to == 3);
  CHECK(def(js, "Ring.pop").from == 5);
  CHECK(def(js, "Ring.pop").to == 7);
}

// The calls and uses of `show` in a file, as one string.
static std::string names_in(const std::string& lang, std::string_view text) {
  const auto file = "a" + project::language_by_id(lang)->exts.front();
  const auto f = lang == "typescript" ? tags(lang.c_str(), text, file) : lexical(lang.c_str(), text, file);
  std::string out;
  for (const auto& d : f.defs) {
    if (!base::to_lower(d.name).ends_with("show")) continue;
    for (const auto& c : d.calls) out += c + "() ";
    for (const auto& u : d.uses) out += u + " ";
  }
  return out;
}

TEST_CASE("definitions: the values in a string are code, the rest of it is not") {
  struct Case {
    const char* lang;
    const char* text;
  };
  const Case cases[] = {
      {"python", "def show(x):\n    return f\"skip(x) {total(x):>8.2f} {{skip(x)}} {x!r}\" + \"{skip(x)}\"\n"},
      {"python", "def show(x):\n    return rf'''\n  {x} skip(x)\n  {total(x)}\n'''\n"},
      {"javascript", "function show(x) {\n  return `<b>${total(x)}</b> skip(x)` + \"${skip(x)}\";\n}\n"},
      {"typescript", "function show(x: number) {\n  return `<b>${total(x)}</b> skip(x)` + \"${skip(x)}\";\n}\n"},
      {"kotlin", "fun show(x: Int): String {\n    return \"all ${total(x)} skip(x) \\${skip(x)}\"\n}\n"},
      {"scala", "def show(x: Int) = {\n  s\"all ${total(x)} skip(x)\" + \"${skip(x)}\"\n}\n"},
      {"dart", "String show(int x) {\n  return 'all ${total(x)} skip(x)';\n}\n"},
      {"csharp", "class A {\n  public string Show(int x) {\n    return $\"all {total(x):F2} {{skip(x)}}\" + \"{skip(x)}\";\n  }\n}\n"},
      {"swift", "func show(x: Int) -> String {\n    return \"all \\(total(x)) skip(x)\"\n}\n"},
      {"ruby", "def show(x)\n  \"all #{total(x)} skip(x)\" + '#{skip(x)}'\nend\n"},
      {"elixir", "defmodule A do\n  def show(x) do\n    \"all #{total(x)} skip(x)\"\n  end\nend\n"},
      {"php", "<?php\nfunction show($x) {\n  return \"all {$x->total()} skip(x)\";\n}\n"},
      {"julia", "function show(x)\n    return \"all $(total(x)) skip(x)\"\nend\n"},
      {"bash", "show() {\n  echo \"all $(total \"$1\") skip me\" '$(skip me)'\n}\n"},
  };
  for (const auto& c : cases) {
    const auto names = std::string(c.lang) + ": " + names_in(c.lang, c.text);
    INFO(names);
    CHECK(base::contains(names, "total"));
    CHECK_FALSE(base::contains(names, "skip"));
  }
}

TEST_CASE("definitions: a string in the value of a string, with values of its own") {
  const auto js = names_in("javascript", "function show(rows) {\n  return `<ul>${rows.map((r) => `<li>${cell(r, \"a}b\")} skip(r)</li>`).join(\"\")}</ul>${foot(rows)} skip()`;\n}\n");
  INFO(js);
  for (const char* name : {"rows.map()", "cell()", "foot()"}) CHECK(base::contains(js, name));
  CHECK_FALSE(base::contains(js, "skip"));
  const auto kt = names_in("kotlin", "fun show(x: Int): String {\n    return \"all ${total(\"skip(x)\", x)} skip(x)\" + tail(x)\n}\n");
  INFO(kt);
  CHECK(base::contains(kt, "total()"));
  CHECK(base::contains(kt, "tail()"));
  CHECK_FALSE(base::contains(kt, "skip"));
  // One that never ends takes nothing with it.
  const auto open = names_in("python", "def show(x):\n    a = f\"{total(x\"\n    return tail(x)\n");
  INFO(open);
  CHECK(base::contains(open, "tail()"));
}

TEST_CASE("definitions: a string over several lines ends neither its function nor its class in Python") {
  const auto f = lexical("python", "class Box:\n    def put(self, x):\n        self.x = f'''\n{total(x)}\n'''.strip()\n\n    def get(self):\n        return self.x\n", "box.py");
  const auto& put = def(f, "Box.put");
  CHECK(put.from == 2);
  CHECK(put.to == 5);
  CHECK(std::ranges::find(put.calls, "total") != put.calls.end());
  CHECK(def(f, "Box.get").to == 8);
}

TEST_CASE("definitions: a language without bodies Karkas can cut gives the file as a whole") {
  const auto f = lexical("haskell", "module Ring where\n\npop :: Int -> Int\npop n = n - 1\n", "Ring.hs");
  CHECK(f.defs.empty());
  CHECK_FALSE(f.rest.empty());
  const auto g = lexical("haskell", "module Ring where\n\npop :: Int -> Int\npop n = n - 2\n", "Ring.hs");
  CHECK(f.rest != g.rest);
}

TEST_CASE("definitions: what a function assigns to outside of it (ADR 0124)") {
  using List = std::vector<std::string>;
  const auto c = analysis::analyze_cpp(R"(static int g_count; int g_seen[4]; struct S { int n; } g_state; int g_read;
int f(int a) {
  int own = 0;
  own += g_read;
  g_count++;
  g_seen[a] = 1;
  g_state.n -= a;
  Config::limit = 3;
  *g_out = 4;
  if (a == g_read) return own;
  return h(&g_read);
}
)",
                                       false);
  CHECK(def(c, "f").writes == List{"g_count", "g_out", "g_seen", "g_state", "limit"});
  const auto py = lexical("python", R"(cache = {}
total = 0
names = []
def f(key, total=1):
    own = {}
    own[key] = 1
    cache[key] = 2
    names.append(key)
    return g(key, limit=3) == cache
def h():
    global total
    total += 1
    local = total
    config.debug = True
)",
                          "a.py");
  CHECK(def(py, "f").writes == List{"cache", "names"});
  CHECK(base::join(def(py, "h").writes, " ") == "config total");
  const auto js = lexical("javascript", R"(let count = 0;
const seen = new Map();
export function f(x) {
  const own = [];
  own.push(x);
  let k = 1;
  k = 2;
  count = count + 1;
  seen.set(x, k);
  if (count === 3 && k <= 4) state.level.n++;
  return items.map((i) => i.n);
}
)",
                          "a.js");
  CHECK(def(js, "f").writes == List{"count", "seen", "state"});
  const auto ts = tags("typescript", R"(let count = 0;
export function f(x: number): void {
  let own = 1;
  own = x;
  count += own;
  table[x] = 1;
}
)",
                       "a.ts");
  CHECK(def(ts, "f").writes == List{"count", "table"});
}

TEST_CASE("definitions: what only its own file can call (ADR 0124)") {
  const auto f = analysis::analyze_cpp(R"(static int a(void) { return 1; }
int b(void) { return a(); }
namespace {
int c() { return 2; }
}
struct S {
  static int d() { return 3; }
};
static int g_x = 1;
static inline int e(void) { return 4; }
)",
                                       false);
  for (const char* name : {"a", "c", "g_x", "e"}) CHECK_MESSAGE(def(f, name).hidden, name);
  for (const char* name : {"b", "S", "S::d"}) CHECK_MESSAGE(!def(f, name).hidden, name);
}
