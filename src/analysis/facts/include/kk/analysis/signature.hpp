#pragma once
// What the facts of the code say about a function, in the forms the cards and the mocks need.
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kk::analysis {

// A method signature decoded from SymbolFact::signature (for mocks).
struct Signature {
  std::string ret;
  std::vector<std::pair<std::string, std::string>> params;  // (type, name); name may be empty
  bool is_const = false;
  bool is_noexcept = false;
};

Signature decode_signature(std::string_view json_text);

// The card form of a C++ type, as the importer writes it into fn lines: no cv or storage words, no
// references, compact pointers and templates ("const std::string &" -> "std::string"). D04 compares
// the return type of a card's fn with the code's in this form (ADR 0029).
std::string card_type(std::string t);

// Call names too common to attribute to one block (D09 skips them; so does import).
const std::set<std::string>& common_call_names();

}  // namespace kk::analysis
