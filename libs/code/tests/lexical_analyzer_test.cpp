#include <doctest/doctest.h>

#include <string_view>

#include "kk/code/analyzer.hpp"
#include "kk/code/lexical.hpp"
#include "kk/core/lang.hpp"

using namespace kk;

namespace {

const index::SymbolFact* sym(const index::FileFacts& f, std::string_view name, std::string_view scope = "~") {
  for (const auto& s : f.symbols) {
    if (s.name == name && (scope == "~" || s.scope == scope)) return &s;
  }
  return nullptr;
}

}  // namespace

TEST_CASE("lexical: the analyzer takes other languages by the file name") {
  code::CodeAnalyzer a;
  index::CodeFile f;
  f.path = "app/mix.py";
  f.role = "impl";
  auto py = a.analyze(f, "def mix(a, b):\n    return a\n");
  REQUIRE(sym(py, "mix") != nullptr);
  CHECK(sym(py, "mix")->exported);
  f.path = "src/mix.cpp";
  auto cpp = a.analyze(f, "int mix(int a, int b) { return a; }\n");
  REQUIRE(sym(cpp, "mix") != nullptr);
  CHECK_FALSE(sym(cpp, "mix")->exported);  // a C++ source exports nothing; its header does
}
