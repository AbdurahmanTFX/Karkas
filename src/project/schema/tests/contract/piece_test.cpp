#include <doctest/doctest.h>

#include "kk/project/piece.hpp"

using namespace kk;

TEST_CASE("piece: a C++ function with its comment, braces in text do not end it, calls and declarations are none") {
  const std::string src =
      "#include <string>\n"
      "int now();\n"
      "\n"
      "// What time it is.\n"
      "// Two lines.\n"
      "std::string Index::now(int a, std::function<void()> f) const {\n"
      "  if (a > 0) {\n"
      "    return \"}\" + std::string(1, '}') + R\"(})\";  // }\n"
      "  }\n"
      "  return \"\";\n"
      "}\n"
      "\n"
      "void other() {\n"
      "  if (now(1)) { now(); }\n"
      "}\n";
  for (const char* name : {"now", "Index::now"}) {
    auto p = project::pieces_of(src, "a.cpp", name);
    REQUIRE_MESSAGE(p.size() == 1, name);
    CHECK(p[0].from == 4);
    CHECK(p[0].to == 11);
    CHECK(p[0].text.starts_with("// What time it is.\n"));
    CHECK(p[0].text.ends_with("  return \"\";\n}\n"));
  }
  CHECK(project::pieces_of(src, "a.cpp", "Other::now").empty());
  CHECK(project::pieces_of(src, "a.cpp", "missing").empty());
}

TEST_CASE("piece: overloads, a constructor with an initializer list, and a class") {
  const std::string src =
      "struct Ring {\n"
      "  Ring(int n) : size_(n), data_{0} {\n"
      "    fill();\n"
      "  }\n"
      "  int at(int i) { return i; }\n"
      "  int at(long i) { return 2; }\n"
      "};\n";
  auto at = project::pieces_of(src, "ring.hpp", "at");
  REQUIRE(at.size() == 2);
  CHECK(at[0].from == 5);
  CHECK(at[1].to == 6);
  auto ring = project::pieces_of(src, "ring.hpp", "Ring");
  REQUIRE_FALSE(ring.empty());
  CHECK(ring[0].from == 1);
  CHECK(ring[0].to == 7);
}

TEST_CASE("piece: JavaScript functions, arrows and methods") {
  const std::string src =
      "const show = (id) => {\n  open(id);\n};\n"
      "function hide(id) {\n  show(`}` + id);\n}\n"
      "class Box {\n  size() {\n    return 1;\n  }\n}\n";
  auto show = project::pieces_of(src, "a.js", "show");
  REQUIRE(show.size() == 1);
  CHECK(show[0].to == 3);
  auto hide = project::pieces_of(src, "a.js", "hide");
  REQUIRE(hide.size() == 1);
  CHECK(hide[0].from == 4);
  CHECK(hide[0].to == 6);
  CHECK(project::pieces_of(src, "a.js", "Box.size").size() == 1);
}

TEST_CASE("piece: a quote in a regular expression, and a brace in a raw string, end nothing (T-0031)") {
  const auto lines = [](const std::string& src, const char* file, const char* name) {
    std::string out;
    for (const auto& p : project::pieces_of(src, file, name)) out += std::to_string(p.from) + "-" + std::to_string(p.to) + " ";
    return out;
  };
  for (const std::string rule : {"/`/g", "/'/", "/[\"/]/", "/{/", "/\\/`/"}) {
    CAPTURE(rule);
    for (const char* file : {"a.js", "a.ts", "a.mjs"}) {
      const std::string src = "const ticks = (s) => s.replace(" + rule + ", 1);\nfunction pages(n) {\n  const half = n / 2, all = `a`.length / 2;\n  return half / all;\n}\nfunction last() {\n  return 1;\n}\n";
      CHECK(lines(src, file, "ticks") == "1-1 ");
      CHECK(lines(src, file, "pages") == "2-5 ");
      CHECK(lines(src, file, "last") == "6-8 ");
    }
  }
  CHECK(lines("fn a() {\n  let s = r#\"\n}\" {\n\"#;\n}\nfn b() {\n}\n", "a.rs", "a") == "1-5 ");
  CHECK(lines("int a() {\n  auto s = R\"x(\n}\" {\n)x\";\n}\nint b() {\n}\n", "a.cpp", "a") == "1-5 ");
  CHECK(lines("func a() {\n  s := `\n} \\`\n}\nfunc b() {\n}\n", "a.go", "a") == "1-4 ");
}

TEST_CASE("piece: Python by its indentation, Ruby by its end") {
  const std::string py =
      "@cached\n"
      "def step(a,\n"
      "         b):\n"
      "    x = a\n"
      "\n"
      "    return x\n"
      "\n"
      "def other():\n"
      "    step(1, 2)\n";
  auto p = project::pieces_of(py, "a.py", "step");
  REQUIRE(p.size() == 1);
  CHECK(p[0].from == 1);
  CHECK(p[0].to == 6);
  auto r = project::pieces_of("def step(a)\n  if a\n    b\n  end\nend\nstep(1)\n", "a.rb", "step");
  REQUIRE(r.size() == 1);
  CHECK(r[0].to == 5);
}

TEST_CASE("piece: the ends of every definition of a file from one reading") {
  const std::string py = "def add(a):\n    return a\n\nclass Ring:\n    def pop(self):\n        return 1\n\nadd(1)\n";
  const project::Cuts c(py, "a.py");
  CHECK(c.end_of(1, "add") == 2);
  CHECK(c.end_of(4, "Ring") == 6);
  CHECK(c.end_of(5, "pop") == 6);
  CHECK(c.end_of(8, "add") == 0);  // a call
  CHECK(c.end_of(99, "add") == 0);
  const std::string js = "function add(a) {\n  return a;\n}\nconst twice = (x) => add(x) + add(x);\n";
  const project::Cuts j(js, "a.js");
  CHECK(j.end_of(1, "add") == 3);
  CHECK(j.end_of(4, "twice") == 4);
}

TEST_CASE("piece: a type without a body does not swallow the function after it where statements end with the line") {
  const std::string go = "type ID int\n\nfunc (i ID) Next() ID {\n\treturn i + 1\n}\n\ntype Ring struct {\n\tsize int\n}\n";
  const project::Cuts g(go, "a.go");
  CHECK(g.end_of(1, "ID") == 0);
  CHECK(g.end_of(3, "Next") == 5);
  CHECK(g.end_of(7, "Ring") == 9);
  const std::string kt =
      "data class Point(val x: Int, val y: Int)\n\nfun add(a: Int): Int {\n    return a\n}\n\nclass Ring(\n    val size: Int,\n) : Base(size),\n    Closeable {\n    fun pop() {\n    }\n}\n";
  const project::Cuts k(kt, "a.kt");
  CHECK(k.end_of(1, "Point") == 0);
  CHECK(k.end_of(7, "Ring") == 13);
  CHECK(k.end_of(11, "pop") == 12);
}

TEST_CASE("piece: a string over several lines belongs to the Python function it stands in, however little it is set in") {
  const std::string py =
      "def usage(x):\n"
      "    return f\"\"\"\n"
      "Usage: {x}\n"
      "\"\"\".strip() + \"\"\"\n"
      "end\"\"\"\n"
      "\n"
      "class Box:\n"
      "    def put(self, x):\n"
      "        '''Keeps it.\n"
      "  Twice.'''\n"
      "\n"
      "    def get(self):\n"
      "        return self.x\n";
  const project::Cuts c(py, "a.py");
  CHECK(c.end_of(1, "usage") == 5);
  CHECK(c.end_of(7, "Box") == 13);
  CHECK(c.end_of(8, "put") == 10);
  CHECK(c.end_of(12, "get") == 13);
}

TEST_CASE("piece: a function whose body is an expression, in Kotlin and Scala, and a sub of Perl") {
  const std::string kt =
      "fun total(x: Int): Int = x * 2\n"
      "fun <T> long(x: T, y: Int = 1): String =\n"
      "    listOf(x)\n"
      "        .map { total(it) }\n"
      "\n"
      "        .joinToString(\n"
      ")\n"
      "fun String.loud(): String {\n"
      "    return uppercase()\n"
      "}\n"
      "fun String.quiet() = lowercase()\n";
  const project::Cuts k(kt, "a.kt");
  CHECK(k.end_of(1, "total") == 1);
  CHECK(k.end_of(2, "long") == 7);
  CHECK(k.end_of(4, "total") == 0);  // a call
  CHECK(k.end_of(8, "loud") == 10);
  CHECK(k.end_of(11, "quiet") == 11);
  const std::string scala =
      "object A {\n"
      "  def show(x: Int)(y: Int => Int): String = {\n"
      "    total(x).toString\n"
      "  }\n"
      "  def total[T](x: T): Int =\n"
      "    x match {\n"
      "      case _ => 1\n"
      "    }\n"
      "  def one = 1\n"
      "  def two: Int => Int = x => 2\n"
      "}\n";
  const project::Cuts s(scala, "a.scala");
  CHECK(s.end_of(1, "A") == 11);
  CHECK(s.end_of(2, "show") == 4);
  CHECK(s.end_of(5, "total") == 8);
  CHECK(s.end_of(9, "one") == 9);
  CHECK(s.end_of(10, "two") == 10);
  const project::Cuts p("sub total {\n  my ($x) = @_;\n  return $x * 2;\n}\nprint total(1);\n", "a.pl");
  CHECK(p.end_of(1, "total") == 4);
  CHECK(p.end_of(5, "total") == 0);
}
