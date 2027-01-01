// Branches of an #if that open a brace and leave its end to the code behind the #endif. To the parser that is a function without an end.
#include <doctest/doctest.h>

#include <algorithm>
#include <string>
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
