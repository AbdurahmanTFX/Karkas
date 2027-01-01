// Branches of an #if that open a brace and leave its end to the code behind the #endif. To the parser that is a function without an end.
#include <doctest/doctest.h>

#include <string>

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

TEST_CASE("branches: where no way closes the braces the file is read as it is written") {
  const auto defs = definitions("int before(void) { return 1; }\nint first(int n) {\n#if A\n  if (n) {\n#else\n  while (n) {\n#endif\n  return 1;\n}\nint last(void) { return 2; }\n");
  CHECK_MESSAGE(defs.find("function before 1-1") != std::string::npos, defs);
  CHECK_MESSAGE(defs.find("function last 10-10") != std::string::npos, defs);
}
