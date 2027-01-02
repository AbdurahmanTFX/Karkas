// Branches of an #if that open a brace and leave its end to the code behind the #endif. To the parser that is a function without an end.
#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/cpp_facts.hpp"
#include "kk/base/text.hpp"

using namespace kk;

namespace {

// "kind name from-to: calls" of every definition but the prototypes, one per line.
std::string definitions(const std::string& text) {
  std::string out;
  for (const auto& d : analysis::analyze_cpp(text, true).defs) {
    if (d.kind != "declaration") out += d.kind + " " + d.name + " " + std::to_string(d.from) + "-" + std::to_string(d.to) + ": " + base::join(d.calls, " ") + "\n";
  }
  return out;
}

std::string symbols(const std::string& text) {
  std::string out;
  for (const auto& s : analysis::analyze_cpp(text, true).symbols) out += s.name + ":" + std::to_string(s.line) + " ";
  return out;
}

std::string hash_of(const std::string& text, const std::string& name) {
  for (const auto& d : analysis::analyze_cpp(text, true).defs) {
    if (d.name == name) return d.hash;
  }
  return "none";
}

const std::string kInside =
    "int first(int n) {\n#ifdef OLD\n  if (a_ready()) {\n#else\n  if (b_ready()) {\n#endif\n    count = n;\n  }\n  return 1;\n}\nint second(void) { return first(2); }\n";

}  // namespace

TEST_CASE("branches: a function whose inner brace opens in both branches is found, with the calls of both") {
  CHECK(definitions(kInside) == "function first 1-10: a_ready b_ready\nfunction second 11-11: first\n");
  CHECK(symbols(kInside) == "first:1 second:11 ");
  const auto f = analysis::analyze_cpp(kInside, true);
  CHECK(f.defs.at(0).writes == std::vector<std::string>{"count"});
  CHECK(f.refs.size() == 3);  // each call once
}

TEST_CASE("branches: a function with a head in each branch is one function, and each name a branch gives it is found") {
  const std::string tail = "  return helper(1);\n}\nint last(void) { return helper(2); }\n";
  CHECK(definitions("#ifdef OLD\nint first(int a) {\n#else\nint first(void) {\n#endif\n" + tail) == "function first 2-7: helper\nfunction last 8-8: helper\n");
  CHECK(definitions("#ifdef WIDE\nint wide(int a) {\n  a_ready();\n#else\nint narrow(void) {\n#endif\n" + tail) ==
        "function wide 2-8: a_ready helper\nfunction narrow 5-8: helper\nfunction last 9-9: helper\n");
}

TEST_CASE("branches: of three and more every one is read, and an #if inside a branch too") {
  CHECK(definitions("int first(int n) {\n#if A\n  if (a_ready()) {\n#elif defined(B)\n  while (b_ready()) {\n#else\n  {\n#endif\n    c_ready();\n  }\n}\nint last(void) { return 2; }\n") ==
        "function first 1-11: a_ready b_ready c_ready\nfunction last 12-12: \n");
  CHECK(definitions("int first(int n) {\n#if A\n#if B\n  if (a_ready()) {\n#else\n  if (b_ready()) {\n#endif\n#else\n  if (c_ready()) {\n#endif\n    n = 2;\n  }\n}\nint last(void) { return 2; }\n") ==
        "function first 1-13: a_ready b_ready c_ready\nfunction last 14-14: \n");
}

TEST_CASE("branches: what one #if opens another with the same condition closes") {
  const std::string last = "}\nint last(void) { return 2; }\n";
  CHECK(definitions("int first(int n) {\n#ifdef A\n  if (a_ready()) {\n#endif\n    b_ready();\n#if defined(A)\n  } else {\n    c_ready();\n  }\n#endif\n" + last) ==
        "function first 1-11: a_ready b_ready c_ready\nfunction last 12-12: \n");
  CHECK(definitions("int first(int n) {\n#ifndef A\n  b_ready();\n#else\n  if (a_ready()) {\n#endif\n    n = 2;\n#ifdef A\n  }\n#endif\n" + last) ==
        "function first 1-11: a_ready b_ready\nfunction last 12-12: \n");
}

TEST_CASE("branches: code that is never compiled opens nothing") {
  CHECK(definitions("int first(int n) {\n#if 0\n  if (old_ready()) {\n#else\n  if (b_ready()) {\n#endif\n    n = 2;\n  }\n}\nint last(void) { return 2; }\n") ==
        "function first 1-9: b_ready\nfunction last 10-10: \n");
}

TEST_CASE("branches: a change in any branch or in its condition changes the function, and no other") {
  const auto hash = hash_of(kInside, "first");
  CHECK(hash != "none");
  for (const auto& [from, to] : {std::pair("a_ready", "x_ready"), std::pair("b_ready", "x_ready"), std::pair("#ifdef OLD", "#ifdef NEW"), std::pair("count = n", "count = 2")}) {
    CAPTURE(from);
    const auto other = base::replace_all(kInside, from, to);
    CHECK(hash_of(other, "first") != hash);
    CHECK(hash_of(other, "second") == hash_of(kInside, "second"));
  }
  CHECK(hash_of("// a word\n\n" + kInside, "first") == hash);
  CHECK(hash_of(kInside, "second") == hash_of("int second(void) { return first(2); }\n", "second"));
}

TEST_CASE("branches: a way through the #ifs that ends in an open brace spoils no other") {
  CHECK(definitions("int before(void) { return 1; }\nint first(int n) {\n#if A\n  if (n) {\n#endif\n  return 1;\n}\nint last(void) { return 2; }\n") ==
        "function before 1-1: \nfunction first 2-7: \nfunction last 8-8: \n");
}

TEST_CASE("branches: one that closes no brace costs the others nothing") {
  CHECK(definitions("#ifndef LEVEL_C\n#define LEVEL_C\nint bad(int n) {\n#if A\n  if (n) {\n#endif\n  return 1;\n}\nint first(int n) {\n#if B\n  if (a_ready()) {\n#else\n  if (b_ready()) {\n#endif\n"
                    "    n = 2;\n#if C\n  } else if (c_ready()) {\n    n = 3;\n#endif\n  }\n}\nint last(void) { return 2; }\n#endif\n") ==
        "function bad 3-8: \nfunction first 9-21: a_ready b_ready c_ready\nfunction last 22-22: \n");
}

TEST_CASE("branches: a type goes on behind its brace, and the header for both languages is read as before") {
  const std::string head = "#ifdef __cplusplus\nextern \"C\" {\n#endif\n", tail = "#ifdef __cplusplus\n}\n#endif\n";
  const std::string ring = "typedef struct ring {\n#ifdef WIDE\n  union {\n    long wide;\n#else\n  union {\n#endif\n    int n;\n  } u;\n} Ring;\nint last(Ring* r);\n";
  CHECK(definitions(head + ring + tail) == "type Ring 4-13: \n");
  CHECK(symbols(head + ring + tail) == "Ring:4 ring:4 last:14 ");
}

TEST_CASE("branches: a way is found also where two conditions exclude each other without saying so") {
  const std::string ends = "#if A\n  }\n#endif\n#if A == 0\n  }\n#endif\n";
  CHECK(definitions("int first(int n) {\n  if (a_ready()) {\n    b_ready();\n" + ends + "  while (n) {\n    c_ready();\n" + ends + "}\nint last(void) { return 2; }\n") ==
        "function first 1-18: a_ready b_ready c_ready\nfunction last 19-19: \n");
}

TEST_CASE("branches: where no way closes the braces the file is read as it is written") {
  const auto defs = definitions("int before(void) { return 1; }\nint first(int n) {\n#if A\n  if (n) {\n#else\n  while (n) {\n#endif\n  return 1;\n}\nint last(void) { return 2; }\n");
  CHECK_MESSAGE(defs.find("function before 1-1") != std::string::npos, defs);
  CHECK_MESSAGE(defs.find("function last 10-10") != std::string::npos, defs);
}

// What a second reader found in this repair.
TEST_CASE("branches: a namespace or extern C that stands in an #if stays the place of what it holds") {
  const auto scopes = [](const std::string& text) {
    std::string out;
    for (const auto& s : analysis::analyze_cpp(text, true).symbols) out += "[" + s.scope + "] " + s.name + " ";
    return out;
  };
  const std::string body = "int mid();\nint end();\n";
  const std::string other = "int first(int n) {\n#ifdef OLD\n  if (a_ready()) {\n#else\n  if (b_ready()) {\n#endif\n    n = 2;\n  }\n  return n;\n}\n";
  for (const std::string when : {"__cplusplus", "USE_NS"}) {
    const std::string begin = "#ifdef " + when + "\nnamespace lib {\n#endif\n", end = "#ifdef " + when + "\n}\n#endif\n";
    CHECK(scopes(begin + body + end) == "[lib] mid [lib] end ");
    CHECK(scopes(begin + body + other + end) == "[lib] mid [lib] end [lib] first ");
    CHECK(scopes("#ifdef " + when + "\nnamespace lib {\nextern \"C\" {\n#endif\n" + body + other + "#ifdef " + when + "\n}\n}\n#endif\n") == "[lib] mid [lib] end [lib] first ");
    CHECK(scopes(begin + "int one();\n" + other + end) == "[lib] one [lib] first ");
  }
  CHECK(scopes("#ifdef __cplusplus\nextern \"C\" {\n#endif\n" + body + other + "#ifdef __cplusplus\n}\n#endif\n") == "[] mid [] end [] first ");
}

TEST_CASE("branches: a change changes the hash also where no text had the branch") {
  std::string many = "int first(int n) {\n";
  for (int i = 0; i < 90; ++i) many += std::string(i == 0 ? "#if" : "#elif") + " A" + std::to_string(i) + "\n  if (f" + std::to_string(i) + "(1)) {\n";
  many += "#endif\n    n = 2;\n  }\n  return n;\n}\n";
  CHECK(definitions(many).starts_with("function first 1-186: f0 f1 f10 "));
  CHECK(hash_of(base::replace_all(many, "f85(1)", "f85(2)"), "first") != hash_of(many, "first"));
  const std::string unclosed = "int first(int n) {\n#if A\n  if (a_ready(1)) {\n#endif\n  return b_ready();\n}\n";
  CHECK(definitions(unclosed) == "function first 1-6: a_ready b_ready\n");
  CHECK(hash_of(base::replace_all(unclosed, "a_ready(1)", "a_ready(2)"), "first") != hash_of(unclosed, "first"));
  const std::string loose = "#ifdef USE_NS\nnamespace lib {\nREGISTER(ring, 1);\n#endif\nint mid() { return 1; }\nint end() { return 2; }\n#ifdef USE_NS\n}\n#endif\n";
  const auto rest = [](const std::string& text) { return analysis::analyze_cpp(text, true).rest; };
  CHECK(rest(loose).size() == 16);
  CHECK(rest(base::replace_all(loose, "ring, 1", "ring, 2")) != rest(loose));
  CHECK(rest(kInside) == rest("int second(void) { return 1; }\n"));  // nothing stands outside of a definition
}

TEST_CASE("branches: the hash of a function does not hang on the functions above it") {
  const std::string above = "int above(int n) {\n#ifdef OLD\n  if (c_ready()) {\n#else\n  while (c_ready()) {\n#endif\n    n = 2;\n  }\n  return n;\n}\n";
  const auto alone = hash_of(kInside, "first");
  CHECK(hash_of(above + kInside, "first") == alone);
  CHECK(hash_of(base::replace_all(above, "#ifdef", "#ifndef") + kInside, "first") == alone);
  CHECK(hash_of(base::replace_all(kInside, "first", "other"), "other") == alone);  // as of every definition: its own name is not in it
  const std::string holder = "struct Ring {\n  int n;\n" + kInside + "};\n";
  CHECK(hash_of(holder, "Ring") == hash_of(base::replace_all(holder, "a_ready", "x_ready"), "Ring"));  // a type is hashed without its methods
}

TEST_CASE("branches: an #if without an #else in one function, one that is always taken in another") {
  CHECK(definitions("int one(int n) {\n#if A\n  if (a_ready()) {\n#elif B\n  if (b_ready()) {\n#endif\n    n = 2;\n  }\n  return n;\n}\nint two(int n) {\n#if C\n  if (c_ready()) {\n#endif\n    n = 2;\n"
                    "#if C\n  }\n#endif\n  return n;\n}\n") == "function one 1-10: a_ready b_ready\nfunction two 11-20: c_ready\n");
}

TEST_CASE("branches: a comment that goes on behind the line of an #if") {
  CHECK(definitions("int first(int n) {\n#ifdef OLD /* before {\n  2.0 { */\n  if (a_ready()) {\n#else\n  if (b_ready()) {\n#endif\n    n = 2;\n  }\n  return n;\n}\nint last(void) { return 2; }\n") ==
        "function first 1-11: a_ready b_ready\nfunction last 12-12: \n");
}

// What a second reader found in the repair of that.
TEST_CASE("branches: a brace that closes in an #if is the end of a namespace only where one began in an #if") {
  const std::string ends = "#ifdef A\n  }\n#endif\n#ifndef A\n  }\n#endif\n";
  const std::string once = "int first(int n) {\n  if (a_ready()) {\n    b_ready();\n" + ends + "  return n;\n}\n";
  CHECK(definitions("int first(int n) {\n  if (a_ready()) {\n    b_ready();\n" + ends + "  while (n) {\n    c_ready();\n" + ends + "}\nint last(void) { return 2; }\n") ==
        "function first 1-18: a_ready b_ready c_ready\nfunction last 19-19: \n");
  CHECK(hash_of(once + kInside, "first") == hash_of(once, "first"));
  CHECK(hash_of("#ifdef N\nnamespace lib {\n#endif\n" + once + "#ifdef N\n}\n#endif\n", "first") == hash_of(once, "first"));
}

TEST_CASE("branches: the type before a definition keeps its semicolon") {
  const std::string two = "#ifdef A\n  if (a()) {\n#else\n  if (b()) {\n#endif\n  }\n";
  const std::string ring = "class Ring {\n  int size() {\n#ifdef A\n    if (c()) {\n#else\n    if (d()) {\n#endif\n    }\n  }\n};\n";
  for (const std::string plain : {"struct Plain { int v; };", "struct Plain { int v; } plain;", "struct Plain { int v; } plain = { 1 };", "int plain[] = { 1, 2 };"}) {
    CAPTURE(plain);
    const auto defs = definitions("int first(int n) {\n" + two + "}\n" + plain + "\n" + ring);
    CHECK_MESSAGE(defs.find("function first 1-8: a b\n") != std::string::npos, defs);
    CHECK_MESSAGE(defs.find("function Ring::size 11-18: c d\n") != std::string::npos, defs);
  }
}

TEST_CASE("branches: what stands beside a definition does not change its hash, and is not lost") {
  const std::string beside = "#ifdef A\nint one(void) { return 1; }\nint two(void) {\n#else\nint two(int a) {\n#endif\n  return 2;\n}\n";
  CHECK(hash_of(base::replace_all(beside, "return 1", "return 3"), "two") == hash_of(beside, "two"));
  CHECK(hash_of(base::replace_all(beside, "return 1", "return 3"), "one") != hash_of(beside, "one"));
  CHECK(hash_of(base::replace_all(beside, "int a", "int b"), "two") != hash_of(beside, "two"));
  CHECK(hash_of(base::replace_all(beside, "#ifdef A", "#ifdef B"), "two") != hash_of(beside, "two"));
  const std::string turned = "#ifdef A\nint two(void) {\n#else\nint one(void) { return 1; }\nint two(int a) {\n#endif\n  return 2;\n}\n";
  CHECK(hash_of(base::replace_all(turned, "return 1", "return 3"), "two") == hash_of(turned, "two"));
  const std::string line = "class Ring {\n  int size() { return n_; } int wide = 1;\n  int n_;\n#ifdef A\n  union {\n    int a;\n#else\n  union {\n#endif\n    int b;\n  } u;\n};\n";
  CHECK(hash_of(base::replace_all(line, "wide = 1", "wide = 2"), "Ring") != hash_of(line, "Ring"));
  CHECK(hash_of(base::replace_all(line, "return n_", "return 0"), "Ring") == hash_of(line, "Ring"));
  const std::string loose = "#ifdef A\nREGISTER(ring, 1);\nint two(void) {\n#else\nint two(int a) {\n#endif\n  return 2;\n}\n";
  const auto rest = [](const std::string& text) { return analysis::analyze_cpp(text, true).rest; };
  CHECK(rest(base::replace_all(loose, "ring, 1", "ring, 2")) != rest(loose));
  CHECK(hash_of(base::replace_all(loose, "ring, 1", "ring, 2"), "two") == hash_of(loose, "two"));
}

TEST_CASE("branches: two functions with one body have every call of it") {
  CHECK(definitions("#if B\nint narrow(int n) {\n#else\nint wide(long n) {\n#endif\n  if (a_ready()) {\n    n = 1;\n#if !A\n  } else if (b_ready()) {\n#else\n  } else {\n    c_ready();\n#endif\n    n = 2;\n  }\n  return n;\n}\n") ==
        "function narrow 2-17: a_ready b_ready c_ready\nfunction wide 4-17: a_ready b_ready c_ready\n");
}

TEST_CASE("branches: in a namespace only the function with the #if is read again, in its namespace") {
  const std::string chain = "int first(int n) {\n#if A\n  if (a_ready()) {\n#elif B\n  if (b_ready()) {\n#else\n  if (c_ready()) {\n#endif\n    n = 2;\n  }\n  return n;\n}\n";
  const auto facts = analysis::analyze_cpp("namespace lib {\nnamespace {\nint before() { return 1; }\n" + chain + "}\nclass Ring {\n  int size();\n};\n}\n", true);
  std::string found;
  for (const auto& s : facts.symbols) found += "[" + s.scope + "] " + s.name + ":" + std::to_string(s.line) + " ";
  CHECK(found.find("first:4") != std::string::npos);
  CHECK(found.find("first:4") == found.rfind("first:4"));
  const auto first = std::ranges::find(facts.defs, "first", &analysis::DefFact::name);
  REQUIRE(first != facts.defs.end());
  CHECK(first->hidden);
  CHECK(first->calls == std::vector<std::string>{"a_ready", "b_ready", "c_ready"});
  CHECK(definitions("#ifdef A\nnamespace a {\nint one() { return a_ready(); }\n#else\nnamespace b {\nint two() { return b_ready(); }\n#endif\nint mid() { return 1; }\n}\nint last() { return 2; }\n") ==
        "function one 3-3: a_ready\nfunction two 6-6: b_ready\nfunction mid 8-8: \nfunction last 10-10: \n");
}

TEST_CASE("branches: two namespaces in one #if, and behind it a function with two names") {
  const auto facts = analysis::analyze_cpp("#ifdef A\nnamespace a {\nint one() { return 1; }\n#else\nnamespace b {\nint two() { return 2; }\n#endif\n#ifdef A\nint three(int n) {\n#else\nint four(int n) {\n#endif\n  return n;\n}\n}\n", true);
  std::string found;
  for (const auto& s : facts.symbols) found += "[" + s.scope + "] " + s.name + " ";
  CHECK(found == "[a] one [b] two [a] three [b] four ");
}

// What the reader found in the third round.
TEST_CASE("branches: a function in the #if that begins its namespace, or behind one that ends a namespace and begins another") {
  const std::string first = "int first(int n) {\n  if (n) {\n    go();\n#ifdef C\n  } else {\n    a_ready();\n  }\n#else\n  }\n  b_ready();\n#endif\n}\n";
  for (const auto& [when, begin] : {std::pair("A", "namespace lib {\n"), std::pair("__cplusplus", "extern \"C\" {\n")}) {
    const std::string open = std::string("#ifdef ") + when + "\n" + begin + first, close = std::string("#ifdef ") + when + "\n}\n#endif\n";
    CHECK(definitions(open + "#endif\nint last() { return 1; }\n" + close) == "function first 3-14: a_ready b_ready go\nfunction last 16-16: \n");
    CHECK(definitions(open + "#else\nint last() { return 1; }\n#endif\n" + close) == "function first 3-14: a_ready b_ready go\nfunction last 16-16: \n");
  }
  const auto scopes = [](const std::string& text) {
    std::string out;
    for (const auto& s : analysis::analyze_cpp(text, true).symbols) out += "[" + s.scope + "] " + s.name + ":" + std::to_string(s.line) + " ";
    return out;
  };
  const std::string turn = "#ifdef C\n}\nnamespace b {\n#endif\n", heads = "#ifdef C\nint first(int n) {\n#else\nint first(long n) {\n  b_ready();\n#endif\n  return 1;\n}\n}\n";
  const std::string nested = "#if !A\nextern \"C\" {\n#ifdef B\n#if C\nint one(int n) {\n#else\nint one(long n) {\n#endif\n  return n;\n}\nint two(int n) {\n#else\nint two(long n) {\n#endif\n  return n;\n}\n#endif\n"
                             "#if !A\nint first(int n) {\n#else\nint first(long n) {\n#endif\n  return n;\n}\n#if !A\n}\n#endif\n";
  CHECK(scopes(nested).ends_with("[] first:19 [] first:21 "));
  CHECK(scopes("namespace a {\n" + turn + heads) == "[b] first:7 [a] first:9 ");
  CHECK(scopes("namespace a {\nint v;\n" + turn + "int mid();\n" + heads).ends_with("[b] first:9 [a] first:11 "));
  CHECK(definitions("namespace a {\n" + turn + "int first(int n) {\n#ifdef C\n  if (a_ready()) {\n#else\n  if (b_ready()) {\n#endif\n  }\n}\n}\n") == "function first 6-13: a_ready b_ready\n");
}

// The search that goes definition by definition.
TEST_CASE("branches: a function that closes its braces with no setting costs the others nothing, and is read with both branches") {
  std::string many, want;
  for (const auto& [name, line] : {std::pair("one", 1), std::pair("two", 11), std::pair("three", 21)}) {
    many += std::string("int ") + name + "(int n) {\n#ifdef A\n  if (a_" + name + "()) {\n#else\n  while (b_" + name + "()) {\n#endif\n  n = 2;\n  c_ready();\n  return n;\n}\n";
    want += std::string("function ") + name + " " + std::to_string(line) + "-" + std::to_string(line + 9) + ": a_" + name + " b_" + name + " c_ready\n";
  }
  CHECK(definitions(many + kInside) == want + "function first 31-40: a_ready b_ready\nfunction second 41-41: first\n");
  CHECK(definitions("class Ring {\n" + many + "};\nint last() { return 1; }\n").ends_with("function last 33-33: \n"));
}

TEST_CASE("branches: a function the parser cannot follow does not swallow those behind it") {
  const std::string lost = "int odd(int n) {\n  switch (n) {\n    case 1: {\n      if (n) {\n        go();\n      } fall_through\n    }\n    case 2: {\n      LOOP(n) {\n      }\n    }\n  }\n}\n";
  std::string behind, want;
  for (int i = 0; i < 6; ++i) {
    behind += "static int f" + std::to_string(i) + "(int n) {\n  return g" + std::to_string(i) + "(n);\n}\n";
    want += "function f" + std::to_string(i) + " " + std::to_string(25 + 3 * i) + "-" + std::to_string(27 + 3 * i) + ": g" + std::to_string(i) + "\n";
  }
  const auto defs = definitions(kInside + lost + behind);
  CHECK_MESSAGE(defs.ends_with(want), defs);
}

TEST_CASE("branches: an #if in an #if that closes the brace of a branch counts once") {
  const std::string ends = "#ifdef A\n  }\n#else\n  }\n#endif\n";
  CHECK(definitions("int first(int n) {\n#ifdef B\n  if (a_ready()) {\n    n = 1;\n#ifdef A\n  }\n#endif\n#ifndef A\n  }\n#endif\n  b_ready();\n#else\n  if (c_ready()) {\n" + ends + "#endif\n  return n;\n}\nint last() { return 2; }\n") ==
        "function first 1-21: a_ready b_ready c_ready\nfunction last 22-22: \n");
  CHECK(definitions("int first(int n) {\n#if defined(A) && (B || !C)\n  if (a_ready()) {\n#endif\n    n = 1;\n#if A && B\n  }\n#elif A && !C\n  }\n#endif\n  return n;\n}\nint last() { return 2; }\n") ==
        "function first 1-12: a_ready\nfunction last 13-13: \n");
}

TEST_CASE("branches: what stands in the #if of one of two namespaces is in that one") {
  const std::string two = "#if !defined(A)\nnamespace n1 {\n#else\nnamespace n2 {\n#endif\n";
  const auto scopes = [](const std::string& text) {
    std::string out;
    for (const auto& s : analysis::analyze_cpp(text, true).symbols) out += "[" + s.scope + "] " + s.name + " ";
    return out;
  };
  CHECK(scopes(two + "#ifdef A\nint one() { return 1; }\n#else\nint two() { return 1; }\n#endif\nint mid() { return 1; }\n#ifdef A\nint last() { return 1; }\n#endif\n}\nint end() { return 1; }\n") ==
        "[n2] one [n1] two [n1] mid [n2] last [] end ");
  CHECK(scopes(two + "#ifdef A\n" + kInside + "#endif\n}\n") == "[n2] first [n2] second ");
  CHECK(scopes("#ifdef A\nnamespace std VISIBLE(default)\n{\n#else\nnamespace own VISIBLE(default)\n{\n#endif\n" + kInside + "}\n").starts_with("[std] first "));
}

TEST_CASE("branches: a class template with values for its types, and a try that is there in one branch") {
  CHECK(definitions("template <class Key, class Less = less<Key>>\nclass Ring {\n  Ring(int n) : n_(n) {}\n  void set(int n) {\n#if EXCEPTIONS\n    try {\n#endif\n    a_ready();\n#if EXCEPTIONS\n    } catch (...) {\n      b_ready();\n    }\n#endif\n  }\n"
                    "  template <int N = 4>\n  int size() {\n    return n_;\n  }\n};\n") == "type Ring 1-19: \nfunction Ring::Ring 3-3: \nfunction Ring::set 4-14: a_ready b_ready\nfunction Ring::size 15-18: \n");
}

TEST_CASE("branches: two functions in one line are two, and a call in each") {
  const auto facts = analysis::analyze_cpp(kInside + "int over(int a) { return go(); } int over(long a) { return go(); }\n", true);
  CHECK(std::ranges::count(facts.defs, "over", &analysis::DefFact::name) == 2);
  CHECK(std::ranges::count(facts.refs, "go", &analysis::RefFact::target) == 2);
  CHECK(facts.refs.size() == 5);
}

TEST_CASE("branches: a header of C for both languages gives all it declares, and the hash of its rest sees the lines for C++") {
  const std::string begin = "#ifdef __cplusplus\nextern \"C\" {\n#endif\n", end = "#ifdef __cplusplus\n}\n#endif\n";
  const std::string body = "typedef struct ring_st RING;\nRING *ring_new(int n);\nint ring_size(const RING *r);\n#ifdef RING_CODE\n" + kInside + "#endif\n";
  CHECK(symbols(begin + body + end) == "RING:4 ring_new:5 ring_size:6 first:8 second:18 ");
  const auto rest = [](const std::string& text) { return analysis::analyze_cpp(text, true).rest; };
  CHECK(rest(begin + body + end) != rest(body));
  CHECK(hash_of(begin + body + end, "first") == hash_of(body, "first"));
}

// What the reader found in the search that goes definition by definition. kInside behind each: a file without such an #if is read as it is written.
TEST_CASE("branches: a brace that ends no definition cuts none in two") {
  for (const auto& [code, want] : std::vector<std::pair<std::string, std::string>>{
           {"S::S() : a{1} { a1(); }\n", "function S::S 1-1: a1\n"},
           {"S::S(int n)\n    : Base{n}\n    , a(n)\n    , b{n}\n{\n  a1();\n}\n", "function S::S 1-7: a1\n"},
           {"typedef enum\n  {\n    X = 1\n  }\nE_t;\n", "type E_t 1-5: \n"},
           {"struct Ring\n{\n  int a;\n}\nfirst_ring, second_ring;\n", "data first_ring 1-5: \n"},
           {"int f() try {\n  a1();\n}\ncatch (...) {\n  a2();\n}\n", "function f 1-6: a1 a2\n"},
           {"void f(int a, V v = {}\n       , int b) {\n  a1();\n}\n", "function f 1-4: a1\n"},
           {"auto f() -> enable_if_t<bool{true},\n  int> {\n  return a1();\n}\n", "function f 1-4: a1\n"},
           {"Ring& Ring::operator=(const Ring& o) {\n  return a1(o);\n}\n", "function Ring::operator= 1-3: a1\n"},
           {"class EXPORT(x) Ring : public Base<sizeof(int)> {\n  int size() { return a1(); }\n};\n", "function Ring::size 2-2: a1\n"},
       }) {
    CAPTURE(code);
    const auto defs = definitions(code + kInside);
    CHECK_MESSAGE(defs.find(want) != std::string::npos, defs);
    CHECK_MESSAGE(defs.find(": a_ready b_ready\n") != std::string::npos, defs);
    CHECK_MESSAGE(defs.find("catch") == std::string::npos, defs);
  }
}

TEST_CASE("branches: a statement with brackets and braces is no function in a function") {
  const auto scopes = [](const std::string& text) {
    std::string out;
    for (const auto& s : analysis::analyze_cpp(text, true).symbols) out += "[" + s.scope + "] " + s.name + " ";
    return out;
  };
  for (const std::string line : {"std::cout << name(p) << Hex{1};", "Vec a(1, 2), b{3};", "p.ok(1) ? T{1} : T{2};", "LOG(INFO) << p.name(1) << T{2};", "std::lock_guard l(m), k{n};", "LOG_ALL\n  FOREACH(x) { a1(); }"}) {
    CAPTURE(line);
    CHECK(scopes("void show(const P& p) { " + line + " }\nnamespace n {\nint g(int a) { return b1(); }\n}\n" + kInside) == "[] show [n] g [] first [] second ");
    const auto defs = definitions("class K {\n  void show() {\n#ifdef C\n    for (;;) {\n#endif\n#ifdef A\n      a1();\n#ifdef C\n    }\n#endif\n#else\n      a2();\n#ifdef C\n    }\n#endif\n#endif\n    " + line + "\n  }\n  int n() { return n1(); }\n};\n");
    CHECK_MESSAGE(defs.starts_with("type K 1-"), defs);
    CHECK_MESSAGE(defs.find("function K::n ") != std::string::npos, defs);
    CHECK_MESSAGE(defs.find("a1 a2") != std::string::npos, defs);
  }
  // One that closes in no setting leaves the next one its namespace, wherever its last brace stands.
  const std::string open = "void show(int p) {\n  BEGIN(p) {\n#ifdef A\n  if (a1()) {\n#else\n  if (a2()) {\n#endif\n  }\n";
  for (const std::string end : {"}\n", "  a3(); }\n", "#ifdef B\n  b3();\n}\n#else\n}\n#endif\n"}) {
    CAPTURE(end);
    CHECK(scopes(open + end + "namespace n {\nint g(int a) { return b1(); }\n}\n" + kInside) == "[] show [n] g [] first [] second ");
  }
}

TEST_CASE("branches: lines for C++ that ask for more than one name") {
  const std::string body = "extern LIBAPI Type1 string_to_one(const char *option) LIB_PURE;\nextern LIBAPI Type2 string_to_two(const char *option) LIB_PURE;\n";
  for (const auto& [when, begin] : {std::pair("#if defined(__cplusplus) || defined(c_plusplus)\n", "extern \"C\" {\n"), std::pair("#if defined(__cplusplus) && !defined(PLAIN)\n", "extern \"C\" {\n"), std::pair("#ifdef LIB_NS\n", "namespace lib {\n")}) {
    CAPTURE(when);
    CHECK(symbols(std::string(when) + begin + "#endif\n" + body + when + "}\n#endif\n") == "string_to_one:4 string_to_two:5 ");
    CHECK(symbols(std::string(when) + begin + "#endif\n" + body) == "string_to_one:4 string_to_two:5 ");  // its end is in another file
  }
}

TEST_CASE("branches: an #if that asks again what the one around it asked") {
  CHECK(definitions("void f(int a) {\n#ifdef V\n  if (a1()) {\n#ifdef A\n    a2();\n#ifdef V\n  }\n#endif\n#else\n    a3();\n#ifdef V\n  }\n#endif\n#endif\n  b1();\n}\n#else\n  c1();\n}\n#endif\n") == "function f 1-19: a1 a2 a3 b1 c1\n");
}

TEST_CASE("branches: a head in each branch and one brace behind them") {
  const std::string two = "#ifdef U\nint wmain(short* a)\n#else\nint main(char* a)\n#endif\n{\n  return run(a);\n}\n";
  CHECK(definitions(two) == "function wmain 2-8: run\nfunction main 4-8: run\n");
  CHECK(definitions(two + kInside) == "function wmain 2-8: run\nfunction main 4-8: run\nfunction first 9-18: a_ready b_ready\nfunction second 19-19: first\n");
  CHECK(hash_of(base::replace_all(two, "run(a)", "run(b)"), "main") != hash_of(two, "main"));
  CHECK(hash_of(base::replace_all(two, "char* a", "char* b"), "main") != hash_of(two, "main"));
  CHECK(definitions("S::S(int n)\n#ifdef A\n  : a(a1(n))\n#else\n  : a(a2(n))\n#endif\n{\n  a3();\n}\n" + kInside).starts_with("function S::S 1-9: a1 a2 a3\n"));
}

TEST_CASE("branches: an #if in an #if stands in the namespaces of both") {
  const auto scope = [](const std::string& text, const std::string& name) {
    std::string out;
    for (const auto& s : analysis::analyze_cpp(text, true).symbols) {
      if (s.name == name) out += "[" + s.scope + "]";
    }
    return out;
  };
  const std::string one = "#ifdef A\nnamespace a1 {\n#else\nnamespace a2 {\n#endif\n}\n", two = "#if !defined(A) || !defined(C)\nnamespace b1 {\n#else\nnamespace b2 {\n#endif\n";
  CHECK(scope(one + two + "#if defined(C) || !defined(A)\nint f();\n#ifndef A\nint g() { return 1; }\n#endif\n#endif\n}\n", "g") == "[b1]");
  CHECK(scope(one + "#if !defined(A) && defined(B)\nnamespace b {\n#endif\n#ifndef A\n#ifndef B\nint g() { return 1; }\n#endif\n#endif\n#if !defined(A) && defined(B)\n}\n#endif\n", "g") == "[]");
  // What a branch says that is never compiled ends with it.
  CHECK(scope("#ifndef B\nnamespace b {\n#endif\n#ifndef B\n#ifdef B\nint f() { return 1; }\n#endif\n#endif\nclass T {\n#ifdef B\nint g(int n) {\n#else\nint h(long n) {\n#endif\n}\n};\n#ifndef B\n}\n#endif\n", "g") == "[T]");
  // With some settings the #if in the middle closes what it opens, with others it does not.
  CHECK(definitions("void f(int a) {\n#if !defined(A) || !defined(B)\n#ifdef A\n  if (a1()) {\n#endif\n#if !defined(C) && !defined(B)\n#ifdef A\n  }\n#endif\n#else\n#ifdef A\n  }\n#endif\n#endif\n#endif\n}\nvoid g() { b1(); }\n") == "function f 1-16: a1\nfunction g 17-17: b1\n");
  CHECK(definitions("void f(int a) {\n#ifndef B\n  if (a1()) {\n#endif\n#if !defined(B) || defined(C)\n#ifndef B\n  }\n#endif\n#else\n  a2();\n#endif\n#ifdef B\n  if (a3()) {\n#endif\n#ifdef B\n  }\n#endif\n}\n") == "function f 1-18: a1 a2 a3\n");
}

// Its braces close in each branch, and the parser still loses its way: the rest of the function, or the one behind it.
TEST_CASE("branches: an #if that cuts a statement in two costs no call and no function") {
  for (const auto& [inner, calls] : std::vector<std::pair<std::string, std::string>>{
           {"  if (a) {\n    a1();\n  }\n#ifdef X\n  else if (x1()) {\n    a2();\n  }\n#endif\n  else {\n    a3();\n  }\n", "a1 a2 a3 x1"},
           {"  if (a) {\n    a1();\n  }\n#ifdef X\n  if (x1()) {\n    a2();\n  }\n#endif\n  else {\n    a3();\n  }\n", "a1 a2 a3 x1"},
           {"  if (a\n#ifdef X\n      && x1()\n#endif\n  ) {\n    a1();\n  }\n", "a1 x1"},
           {"  for (int i = 0;\n#ifdef X\n       i < x1();\n#else\n       i < y1();\n#endif\n       ++i) {\n    a1();\n  }\n", "a1 x1 y1"},
           {"  run(a,\n#ifdef X\n      x1(),\n#else\n      y1(),\n#endif\n      a1());\n", "a1 run x1 y1"},
           {"#ifdef X\n  while (x1())\n#endif\n  {\n    a1();\n  }\n", "a1 x1"},
       }) {
    CAPTURE(inner);
    const auto code = "int f(int a) {\n" + inner + "  z1();\n}\n";
    const auto n = std::to_string(std::ranges::count(code, '\n'));
    CHECK(definitions(code + kInside).starts_with("function f 1-" + n + ": " + calls + " z1\n"));
    std::string twice = base::replace_all(code, "int f(", "int f2(");
    const auto defs = definitions(code + twice + "int g(int a) {\n  return b1(a);\n}\n");
    CHECK_MESSAGE(defs.find("function f2 ") != std::string::npos, defs);
    CHECK_MESSAGE(defs.find("function g ") != std::string::npos, defs);
  }
  CHECK(definitions("struct Ring {\n  int a(int n\n#ifdef X\n        , int m\n#endif\n  ) {\n    return a1();\n  }\n  int b(int n) { return b1(); }\n};\n") ==
        "type Ring 1-10: \nfunction Ring::a 2-8: a1\nfunction Ring::b 9-9: b1\n");
  // A list is none: {1}, #endif {2}.
  CHECK(definitions("static struct Row rows[] = {\n  {1, a1},\n#ifdef X\n  {2, a2},\n#endif\n  {3, a3},\n};\nint g(int a) {\n  return b1(a);\n}\n").ends_with("function g 8-10: b1\n"));
}

TEST_CASE("branches: an #if that cuts the head of a definition") {
  const std::string last = "int last(int a) { return z1(a); }\n";
  const auto method = [](const std::string& name, const std::string& call) { return "#ifdef A\n  template <class T>\n#endif\n  int " + name + "(T a) { return " + call + "(); }\n"; };
  CHECK(definitions("struct K {\n" + method("f", "b1") + method("g", "b2") + "};\n" + last) == "type K 1-10: \nfunction K::f 3-5: b1\nfunction K::g 7-9: b2\nfunction last 11-11: z1\n");
  CHECK(symbols("struct K {\n" + method("f", "b1") + method("g", "b2") + "};\n" + last) == "K:1 f:5 g:9 last:11 ");
  // A body in each branch.
  const std::string bodies = "#ifdef A\n  { return b1(); }\n#else\n  { return b2(); }\n#endif\n";
  CHECK(definitions("int f(int a)\n" + bodies + last) == "function f 1-5: b1 b2\nfunction last 7-7: z1\n");
  CHECK(definitions("struct K {\n  int f(int a) const\n" + bodies + "  int g() { return b3(); }\n};\n" + last) ==
        "type K 1-9: \nfunction K::f 2-6: b1 b2\nfunction K::g 8-8: b3\nfunction last 10-10: z1\n");
  // What a constructor begins with.
  CHECK(definitions("K::K(int p)\n    : a_(p),\n#ifdef A\n      b_(p),\n#endif\n      c_(p) {\n  b1();\n}\n" + last) == "function K::K 1-8: b1\nfunction last 9-9: z1\n");
  for (const std::string heads : {"K::K(int a) : x{a}\n#else\nK::K() : x{0}\n", "K::K(int a) : x(a)\n#else\nK::K() : x(0)\n"}) {
    CHECK(definitions("#ifdef A\n" + heads + "#endif\n{\n  b1();\n}\n" + last) == "function K::K 2-8: b1\nfunction last 9-9: z1\n");
  }
  CHECK(definitions("K::K(int p) :\n    a{ 1 },\n#ifdef A\n    c{ p }\n#else\n    c{ 2 }\n#endif\n{\n  b1();\n}\n" + last) == "function K::K 1-10: b1\nfunction last 11-11: z1\n");
  // Parameters, one more with A.
  CHECK(definitions("int f(int a,\n#ifdef A\n      int b)\n#else\n      long b, int c)\n#endif\n{\n  return b1();\n}\n" + last) == "function f 1-9: b1\nfunction last 10-10: z1\n");
}

TEST_CASE("branches: an #if that cuts a list of values") {
  CHECK(definitions("int f(int a) {\n  S v{\n    1,\n#ifdef A\n    b1(),\n#else\n    {2, 3},\n#endif\n  };\n  return b2(v);\n}\nint last(int a) { return z1(a); }\n") ==
        "function f 1-11: b1 b2\nfunction last 12-12: z1\n");
}

TEST_CASE("branches: behind an #if whose branches end with a type its statement goes on") {
  CHECK(symbols("#if C\nint f(void)\n{\n  a1();\n}\nstruct E { int a; }\n#else\nint f(void)\n{\n#ifdef B\n  a2();\n}\n#else\n  a3();\n}\n#endif\nstruct E { int b; }\n#endif\n;\nint last(void) { return 1; }\n") ==
        "f:2 E:6 f:8 E:17 last:20 ");
}

TEST_CASE("branches: an #if in the #if behind a namespace with two names stands in the one it is compiled with") {
  const auto f = analysis::analyze_cpp("#ifdef A\nnamespace n1 {\n#else\nnamespace n2 {\n#endif\n#if !defined(A) || defined(C)\n#ifndef C\nint f(int n) { return n; }\n#endif\n#endif\n}\n", true);
  REQUIRE(f.symbols.size() == 1);
  CHECK(f.symbols[0].scope == "n2");
}

TEST_CASE("branches: two heads the parser reads in different ways go with every branch of the body") {
  const std::string body = "{\n#ifdef C\n  if (d1()) {\n#else\n  while (d2()) {\n#endif\n    b1();\n  }\n}\n";
  CHECK(definitions("#ifdef A\nint f(a) int a;\n#else\nint f(int a)\n#endif\n" + body).ends_with(": b1 d1 d2\n"));
  CHECK(definitions("#ifdef A\nbool K::operator==(const K& o) const\n#else\nbool K::operator!=(const K& o) const\n#endif\n" + body) ==
        "function K::operator== 2-14: b1 d1 d2\nfunction K::operator!= 4-14: b1 d1 d2\n");
}

TEST_CASE("branches: the calls of a branch with which no braces close are found too") {
  CHECK(definitions("int f(int a)\n{\n#ifdef H\n  if (a & 1) {\n#  ifdef D\n    return b1();\n  }\n#  else\n    return b2();\n#  endif\n#endif\n  return b3();\n}\nint last(int a) { return z1(a); }\n")
            .starts_with("function f 1-13: b1 b2 b3"));
}

// LIB_END alone is no statement somebody has cut: the guard of a header is no choice.
TEST_CASE("branches: a macro at the end of an #if cuts nothing, and the #includes behind one are found") {
  const auto includes = [](const std::string& text) {
    std::string out;
    for (const auto& r : analysis::analyze_cpp(text, true).refs) {
      if (r.kind == "include") out += r.target + ":" + std::to_string(r.line) + (r.system ? "s " : " ");
    }
    return out;
  };
  const std::string head = "#ifndef LIB_H\n#define LIB_H\nLIB_BEGIN\nLIB_OLD(use_other) int f(int a);\n";
  CHECK(symbols(head + "LIB_END\n#endif\n") == "f:4 ");
  CHECK(symbols(head + "LIB_DECLARE(x)\n#endif\n") == "f:4 ");
  CHECK(includes("#include <a.h>\n" + kInside + "LIB_END\n\n#ifdef B\n#pragma warning(pop)\n#endif\n\n#include \"b/c.h\"\n#  include <d.hpp>  // what for\n") == "a.h:1s b/c.h:19 d.hpp:20s ");
  CHECK(includes(kInside + "static int t[] = {\n  1,\n#include \"b/c.h\"\n  2};\nvoid g(void) {\n  h(\n#include \"d.h\"\n  );\n}\n") == "b/c.h:14 d.h:18 ");
}

TEST_CASE("branches: a class whose name stands behind a macro with brackets, or behind a template with values, in an #if or around one") {
  const std::string body = "  int set(int a) { return b1(a); }\n  int get() { return b2(); }\n};\nint last(int a) { return z1(a); }\n";
  CHECK(definitions("class LIB_ONLY(LIB_API) K\n{\n  static constexpr bool always =\n#ifdef A\n      true\n#else\n      false\n#endif\n      ;\n" + body) ==
        "type K 1-12: \nfunction K::set 10-10: b1\nfunction K::get 11-11: b2\nfunction last 13-13: z1\n");
  CHECK(definitions("template <class T, class L =\n#ifndef A\n  typename either<is<T>::value, one<T>, void>::type,\n#else\n  void,\n#endif\n  class M = void>\nclass K : public B {\n" + body) ==
        "type K 1-11: \nfunction K::set 9-9: b1\nfunction K::get 10-10: b2\nfunction last 12-12: z1\n");
}

TEST_CASE("branches: what the parser follows only as it is written is not lost") {
  // A part of a class, where a list goes on in an #if.
  CHECK(definitions("#ifndef A\n  , r_(r)\n  virtual ~K() {\n    b1();\n  }\n#endif\nprotected:\n#ifndef B\n  void first() {\n    b2();\n  }\n#endif\n") == "function ~K 3-5: b1\nfunction first 9-11: b2\n");
}

TEST_CASE("branches: a head in capitals with its body in the branches is a function") {
  const std::string bodies = "#if E\n{\n  return k(B);\n}\n#else\n{\n  return f(B);\n}\n#endif\n", last = "int g() { return h(); }\n";
  CHECK(definitions("BOOL CRC(BYTE B)\n" + bodies + last) == "function CRC 1-9: f k\nfunction g 11-11: h\n");
  CHECK(definitions("VOID CALLBACK TIMERPROC(HWND W, UINT_PTR I)\n#if E\n;\n#else\n{\n  n(W);\n}\n#endif\n" + last) == "function TIMERPROC 1-7: n\nfunction g 9-9: h\n");
  CHECK(definitions("struct RGB\n{\n  RGB()\n#if E\n  { m(); }\n#else\n  { n(); }\n#endif\n  " + last + "};\n") == "type RGB 1-10: \nfunction RGB::RGB 3-7: m n\nfunction RGB::g 9-9: h\n");
  CHECK(definitions("struct K\n{\n  K()\n#if E\n  = default;\n#else\n  {}\n#endif\n  " + last + "};\n") == "type K 1-10: \nfunction K::K 3-7: \nfunction K::g 9-9: h\n");
  // With a macro behind the parameters.
  CHECK(definitions("struct RGB {\n  RGB() NOEX\n#if E\n  = default;\n#else\n  { m(); }\n#endif\n  " + last + "};\n") == "type RGB 1-9: \nfunction RGB::RGB 2-6: m\nfunction RGB::g 8-8: h\n");
  CHECK(definitions("VOID ABC() NOEX\n" + bodies + last) == "function ABC 1-9: f k\nfunction g 11-11: h\n");
  CHECK(definitions("struct K {\n  CX K() NOEX\n#if E\n  = default;\n#else\n  : a(f()) { m(); }\n#endif\n  " + last + "};\n") == "type K 1-9: \nfunction K::K 2-6: f m\nfunction K::g 8-8: h\n");
  // In a function a macro stands before a block in each branch.
  CHECK(definitions("int f(int a) {\n  LOCK(a)\n#if E\n  { m(); }\n#else\n  { n(); }\n#endif\n  return 1;\n}\n" + last) == "function f 1-9: LOCK m n\nfunction g 10-10: h\n");
}

TEST_CASE("branches: a class whose bases are named with calls of macros is read member by member") {
  // boost/contract/detail/operation/public_function.hpp
  const std::string members = "#if !defined(I) || !defined(P) || !defined(X) || !defined(E)\n  void init() {\n    if (!a1()) {\n#ifndef A\n      if (a2()) return;\n#endif\n      {\n#ifndef A\n        b0();\n#endif\n#ifndef P\n#ifndef Q\n        b1();\n      }\n#else\n      }\n      b2();\n#endif\n"
                              "#else\n      }\n#endif\n    } else {\n#ifndef P\n      b4();\n#endif\n    }\n  }\n#endif\npublic:\n#if !defined(Y) || !defined(X) || !defined(E)\n  ~K() LIB_NOEXCEPT_IF(false) {\n    b5();\n  }\n#endif\n};\nint last() { return z1(); }\n";
  CHECK(definitions("class K : public base<O, C LIB_ARGS(1, Args)> {\npublic:\n" + members) ==
        "type K 1-37: LIB_ARGS\nfunction K::init 4-29: a1 a2 b0 b1 b2 b4\nfunction K::~K 33-35: b5\nfunction last 38-38: z1\n");
  CHECK(definitions("class K : public base<O, C LIB_ARGS(1, Args)> {\npublic:\n  explicit K(int a) : base<O, C LIB_ARGS(1, Args)>(a LIB_ARGS(1, a)) {}\n" + members) ==
        "type K 1-38: LIB_ARGS\nfunction K::K 3-3: LIB_ARGS\nfunction K::init 5-30: a1 a2 b0 b1 b2 b4\nfunction K::~K 34-36: b5\nfunction last 39-39: z1\n");
}

TEST_CASE("branches: a list of first values that ends in a brace belongs to the constructor") {
  const std::string bodies = "#if E\n  { m(); }\n#else\n  { n(); }\n#endif\n  int a_;\n};\n";
  CHECK(definitions("struct K\n{\n  K(int a) : a_{a}\n" + bodies) == "type K 1-10: \nfunction K::K 3-7: m n\n");
  CHECK(definitions("struct K\n{\n  explicit K(int a) noexcept : b_(a), a_{a}\n" + bodies) == "type K 1-10: \nfunction K::K 3-7: m n\n");
  CHECK(definitions("struct K\n{\n  Q_PROPERTY(x)\npublic:\n  int f() const {\n    return b1();\n  }\n  int g()\n" + bodies) == "type K 1-15: \nfunction K::f 5-7: b1\nfunction K::g 8-12: m n\n");
}

// "kind name from, ..." of every definition, then "kind name:line [scope], ..." of every symbol.
std::string all_of(const std::string& text) {
  const auto f = analysis::analyze_cpp(text, true);
  std::string out;
  for (const auto& d : f.defs) out += d.kind + " " + d.name + " " + std::to_string(d.from) + ", ";
  out += "| ";
  for (const auto& s : f.symbols) out += s.kind + " " + s.name + ":" + std::to_string(s.line) + " [" + s.scope + "], ";
  return out;
}

TEST_CASE("branches: a definition that lost its class in one of the texts is one definition, with its class") {
  const std::string note = "\"This is no longer supported, and has no effect at all. If the intention is to turn it off, use the other one instead.\"";
  CHECK(all_of("#ifndef G\nclass API K\n{\npublic:\n    enum F {\n        A = 1,\n#if D\n        B DEP(\n            " + note +
               "\n        ) = A\n#endif\n    };\n    FLAGS(Fs, F)\n    K();\n    K::Fs flags() const { return m; }\n    void set(Fs f, bool on = true);\n};\n#endif\n") ==
        "type K 2, type K::F 5, declaration K::K 14, function K::flags 15, declaration K::set 16, | class K:2 [], enum F:5 [K], method flags:15 [K], method set:16 [K], ");
  CHECK(all_of("#ifndef G\nclass API Dir\n{\n    enum Filter { Dirs        = 0x001,\n#if D\n                  Modified DEP(" + note +
               ") = 0x080,\n#endif\n    };\n    enum SortFlag { Name        = 0x00,\n    };\n};\n#endif\n") ==
        "type Dir 2, type Dir::Filter 4, type Dir::SortFlag 9, | class Dir:2 [], enum Filter:4 [Dir], enum SortFlag:9 [Dir], ");
  // Of code that does not add up: to one text lib_constexpr is a macro before the name, to the other it is the type of what it returns.
  const auto span = all_of("class span\n{\n#if HAVE( DEFAULT )\n        ( Extent == 0 ) ||\n#endif\n    lib_constexpr span() lib_noexcept\n        , size_( count )\n    {\n        );\n    }\n"
               "    lib_constexpr_exp span( pointer first, pointer last )\n    lib_constexpr14 span & operator=( span const & other ) lib_noexcept\n    return to< const typename std::remove_pointer<EP>::type >( cont );\n}\n");
  CHECK(span.contains("declaration span::operator= 12, "));
  CHECK(!span.contains("declaration operator= 12, "));
  const std::string cut = "int z(int a) { return g(a,\n#if C\n 1\n#else\n 2\n#endif\n ); }\n";
  CHECK(all_of("struct A { struct B { struct A { int x; }; }; };\n" + cut).starts_with("type A::B::A 1, type A::B 1, type A 1, function z 2, | "));
  CHECK(definitions("struct list { struct node { struct list {\n  int x;\n};\n  int y;\n};\n};\n" + cut) == "type list::node::list 1-3: \ntype list::node 1-5: \ntype list 1-6: \nfunction z 7-13: g\n");
  // Another class of that name stands elsewhere, a specialization. The parser lost this one, but not its name (unicode/utfiterator.h).
  CHECK(all_of(R"cpp(namespace N {
class UTFImpl<
        E<sizeof(typename I<U>) == 1>> {
    U_FORCE_INLINE static void inc(UnitIter &p, const LimitIter &limit) {
    }
    U_FORCE_INLINE static CodeUnits<A, UnitIter> readAndInc(
            UnitIter &p0, UnitIter &p, const LimitIter &limit) {
        if (p != limit &&
                (c >= 0xe0 ?
                    c >= 0xc2 && (c &= 0x1f, 1)) &&
                (t = *p - 0x80) <= 0x3f) {
            g();
        }
    }
    U_FORCE_INLINE static CodeUnits<A, UnitIter> decAndRead(UnitIter start, UnitIter &p) {
        if (p != start) {
            {
                g();
            }
        }
    }
};
template<typename A, int b, typename UnitIter, typename LimitIter>
class UTFImpl<
        E<sizeof(typename I<U>) == 2>> {
    U_FORCE_INLINE static CodeUnits<A, UnitIter> readAndInc(
            UnitIter &p0, UnitIter &p, const LimitIter &limit) {
    }
};
        std::enable_if_t<sizeof(typename prv::iter_value_t<UnitIter>) == 4>> {
    U_FORCE_INLINE static int sub(int s) {
    }
};
}
#ifndef DOX
template<typename A, int b, typename UnitIter>
#endif
class M {};
)cpp")
            .contains("function UTFImpl::inc 4, "));
  // Two of one line are two.
  CHECK(all_of("struct S { void f() { a(); } }; void f() { b(); }\nvoid g() {\n#if A\n  if (x) {\n#else\n  if (y) {\n#endif\n  }\n}\n") ==
        "function S::f 1, type S 1, function f 1, function g 2, | struct S:1 [], method f:1 [S], function f:1 [], function g:2 [], ");
}

TEST_CASE("branches: a definition is not given a class that ends before it") {
  CHECK(all_of("namespace n {\nclass Q\n{\n#if A\n    void impl(int a)\n#else\n    void impl(int a, int b)\n#endif\n    {\n        g1();\n    }\n};\ntemplate<typename P>\nstruct C<P, enable_if_t<\n"
               "    is_same_v<decltype(m<P>(forward<F>(declval<F>()))), int *>>\n> : true_type {};\nint f() { return g2(); }\n}\n") ==
        "type Q 2, function Q::impl 5, type C 13, function f 17, | class Q:2 [n], method impl:5 [n::Q], method impl:7 [n::Q], struct C:14 [n], function f:17 [n], ");
}

TEST_CASE("branches: thousands of #elif, each with names of its own, are read in no time") {
  const auto begin = std::chrono::steady_clock::now();
  std::string chain = "int f() {\n#if defined(V)\n  if (a()) {\n";
  for (int i = 0; i < 1500; ++i) chain += "#elif defined(V" + std::to_string(i) + ") && defined(W" + std::to_string(i) + ")\n  while (b" + std::to_string(i % 3) + "()) {\n";
  CHECK(definitions(chain + "#endif\n  c();\n  }\n}\nint last() { return d(); }\n") == "function f 1-3007: a b0 b1 b2 c\nfunction last 3008-3008: d\n");
  CHECK(std::chrono::steady_clock::now() - begin < std::chrono::seconds(25));  // it took 40 s, and takes 6, without optimization
}

TEST_CASE("branches: what was made to take long takes no longer than the code is long") {
  const auto begin = std::chrono::steady_clock::now();
  const auto line = [](const std::string& when) { return symbols("#if " + when + "\nint x(int a);\n#endif\n" + kInside); };
  const auto many = [](const std::string& x, int n) { std::string out; while (n-- > 0) out += x; return out; };
  CHECK(line(many("(", 40000) + "A" + many(")", 40000)) == "x:2 first:4 second:14 ");
  CHECK(line(many("!", 40000) + "A") == "x:2 first:4 second:14 ");
  CHECK(line(many("A||", 50000) + "A") == "x:2 first:4 second:14 ");
  std::string names = "A", chain, nested, ends;
  for (int i = 0; i < 3000; ++i) names += " || defined(X" + std::to_string(i) + ")";
  CHECK(line(names) == "x:2 first:4 second:14 ");
  for (int f = 0; f < 2; ++f) {
    chain += "int f" + std::to_string(f) + "(int a) {\n";
    for (int i = 0; i < 30; ++i) chain += "#ifdef N" + std::to_string(i % 15) + "\n  if (a()) {\n#else\n  while (b()) {\n#endif\n    c();\n  }\n";
    for (int i = 0; i < 60; ++i) chain += (i == 0 ? "#if K" : "#elif K") + std::to_string(i) + "\n  if (k" + std::to_string(i) + "()) {\n";
    chain += "#else\n  {\n#endif\n  }\n  BEGIN(x) {\n}\n";
  }
  CHECK(definitions(chain).find("function f1 ") != std::string::npos);
  for (int i = 0; i < 300; ++i) {
    nested += "#ifdef N" + std::to_string(i) + "\n  if (a()) {\n#else\n";
    ends += "#endif\n";
  }
  CHECK(definitions("int f(int a) {\n" + nested + "  {\n" + ends + "  }\n}\n").starts_with("function f 1-"));
  std::string body, members;
  for (int i = 0; i < 200; ++i) {
    const auto n = std::to_string(i);
    body += "#ifdef N" + n + "\n  if (a()) {\n#else\n  while (b()) {\n#endif\n    c" + n + "();\n  }\n";
    members += "#ifdef N" + n + "\n  template <class T>\n#endif\n  int m" + n + "(T a) { return b" + n + "(); }\n";
  }
  CHECK(definitions("#ifdef A\nint f(a) int a;\n#else\nint f(int a)\n#endif\n{\n" + body + "}\n").find(" c199") != std::string::npos);
  CHECK(definitions("struct K {\n" + members + "};\n").find("K::m199 799-801: b199\n") != std::string::npos);
  CHECK(std::chrono::steady_clock::now() - begin < std::chrono::seconds(60));  // 6 s where this was written, without optimization
}
