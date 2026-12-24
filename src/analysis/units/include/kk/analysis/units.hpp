#pragma once
// The functions, types and constants of a project and who uses whom (docs/adr/0095): what the parts of a block are made
// of. Read from the facts of the files alone; nothing is stored.
#include <compare>
#include <cstddef>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {

struct CodeSpan {
  std::string path;  // from the root of the project
  int from = 0;
  int to = 0;
  bool prototype = false;  // declared here, defined elsewhere
  auto operator<=>(const CodeSpan&) const = default;
};

// Everything one name means in a block: overloads and prototypes are one unit, a method is a unit beside its class.
struct Unit {
  std::string block;
  std::string name;           // "parse", "Ring::pop"; "impact.cpp:names_of" where two files each have their own
  std::string kind;           // function | type | data | macro | file (what is left of a file outside its definitions)
  std::vector<CodeSpan> at;   // the bodies first
  std::string hash;           // of its code; the same wherever in the block it stands
  int lines = 0;              // of its bodies, a class without what is written inside it
  bool exported = false;      // other blocks may name it
  std::vector<std::string> flows;  // "env:HOME", "file:conf/app.toml"
  // The name without the file before it.
  [[nodiscard]] std::string_view plain() const;
  // "Ring" of "Ring::pop"; "" outside a class.
  [[nodiscard]] std::string_view owner() const;
};

struct UnitEdge {
  std::size_t from = 0, to = 0;
  bool call = false;  // a call; otherwise a type, a constant or a macro is used
  auto operator<=>(const UnitEdge&) const = default;
};

struct UnitGraph {
  std::vector<Unit> units;      // by block, then by name
  std::vector<UnitEdge> edges;  // by from, then to; inside a block and along the links of the cards

  [[nodiscard]] std::optional<std::size_t> find(std::string_view block, std::string_view name) const;
  // The units of a block: [first, last).
  [[nodiscard]] std::pair<std::size_t, std::size_t> of(std::string_view block) const;
  [[nodiscard]] std::span<const UnitEdge> out(std::size_t unit) const;
  [[nodiscard]] std::vector<std::vector<std::size_t>> callers() const;  // for each unit, who has an edge to it
  // What a unit is made with and does not call: types, constants and macros, through each other, with what the value of a
  // constant calls; where a language keeps its constants in the file itself, the rest of that file. In the order of `units`.
  [[nodiscard]] std::vector<std::size_t> made_with(std::size_t unit) const;
  // What several units share without a call → the units; only what two of them name.
  [[nodiscard]] std::map<std::string, std::vector<std::size_t>> shared() const;
};

// The units of every block, without tests and mocks. A call goes to a unit of the same file, then of the block, then to
// what a linked block shows; a method called on an object only where its class is named near the call.
UnitGraph build_units(const project::Schema& schema, const IndexFacts& facts);

}  // namespace kk::analysis
