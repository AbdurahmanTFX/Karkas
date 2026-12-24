#include "kk/analysis/signature.hpp"

#include <doctest/doctest.h>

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
