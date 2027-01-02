#include "kk/analysis/signature.hpp"

#include <doctest/doctest.h>

#include <string>

#include "kk/analysis/cpp_facts.hpp"

using kk::analysis::card_type;

TEST_CASE("a type of the code in the form of a card") {
  CHECK(card_type("const std::string &") == "std::string");
  CHECK(card_type("  static inline constexpr int ") == "int");
  CHECK(card_type("const unsigned  long\tint") == "unsigned long int");
  CHECK(card_type("struct Ring::Slot const * const *") == "Ring::Slot**");
  CHECK(card_type("std::map< std::string , std::vector<const int *> > &&") == "std::map<std::string,std::vector<int*>>");
  CHECK(card_type("int size = 4") == "int size");
  CHECK(card_type("\"Later\"") == "Later");
  CHECK(card_type("#private") == "private");
  CHECK(card_type("").empty());
  CHECK(card_type("const &").empty());
}

TEST_CASE("a word that only begins like one of the language stays") {
  CHECK(card_type("constant") == "constant");
  CHECK(card_type("my_class") == "my_class");
  CHECK(card_type("Struct<enumerator>") == "Struct<enumerator>");
}

TEST_CASE("a byte that is no UTF-8 in a signature ends nothing") {
  const auto of = [](const std::string& code) {
    const auto facts = kk::analysis::analyze_cpp(code, true);
    REQUIRE(facts.symbols.size() == 1);
    CHECK(facts.symbols[0].name == "read");
    return kk::analysis::decode_signature(facts.symbols[0].signature);
  };
  CHECK(of("R\xffng read(int n);\n").ret == "R\xef\xbf\xbdng");  // U+FFFD in its place
  const auto said = of("void read(int n, Caf\xe9 x);\n");
  REQUIRE(said.params.size() == 2);
  CHECK(said.params[0].first == "int");
  CHECK(of("void read(int n /* na\xefve */);\n").params.size() == 1);
}
