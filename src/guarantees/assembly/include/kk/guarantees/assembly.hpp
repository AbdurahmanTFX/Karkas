#pragma once
// The formulas of the parts put together (docs/adr/0095): who meets which need, what a block or a group promises to the
// outside and asks of it. Everything here is computed from the cards and the code, no card holds it.
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::guarantees {

struct PartNode {
  std::string block, name;
  const project::Block* card = nullptr;
  bool declared = false;            // the card has a line for it; false: the whole block, nothing is divided yet
  std::vector<std::size_t> units;   // of the graph
  int lines = 0;
  std::vector<std::size_t> uses, used_by;  // parts, sorted; itself left out
  bool exported = false;            // another block may name something of it
  std::vector<const project::Give*> gives;
  std::vector<const project::Need*> needs;
  [[nodiscard]] std::string id() const { return block + ":" + name; }
};

// How a need is met.
enum class Met {
  Given,    // a part this one uses gives it
  Named,    // by= names a guarantee that says it
  Outside,  // by=outside: the environment, the user, another program
  Trusted,  // by=<block>: a block without a formula, nothing was compared
  Unknown,  // a part this one uses has no formula yet
  Broken,   // by= names a guarantee that is gone or no longer says it
  Nobody,   // whoever this part uses has a formula, and none gives it
};
std::string_view to_string(Met m);

struct Support {
  std::size_t part = 0;
  const project::Need* need = nullptr;
  Met met = Met::Nobody;
  std::vector<std::pair<std::size_t, const project::Give*>> by;  // the guarantees that say it, by part
};

// The parts of a project with their formulas. Points into the schema and the graph it was made from.
struct Assembly {
  const project::Schema* schema = nullptr;
  const analysis::UnitGraph* graph = nullptr;
  std::vector<PartNode> parts;     // by block, then as on the card
  std::vector<std::size_t> of_unit;  // the part of each unit
  std::vector<Support> support;    // one a need, by part, then as on the card
  std::vector<std::vector<std::string>> circles;  // guarantees that rest on each other, "io:ring.G1"

  [[nodiscard]] std::optional<std::size_t> find(std::string_view block, std::string_view part) const;
  [[nodiscard]] std::optional<std::size_t> find(std::string_view id) const;  // "io:ring"
  [[nodiscard]] std::pair<std::size_t, std::size_t> of(std::string_view block) const;  // [first, last)
  // Parts that something outside `scope` uses; when nothing is, those another block may name.
  [[nodiscard]] std::vector<std::size_t> visible(std::string_view scope) const;
  // The guarantees that still follow when `holds` says which needs and guarantees are lost, by "io:ring.G1".
  [[nodiscard]] std::vector<std::string> lost(const std::function<bool(const std::string& ref)>& is_lost) const;
};
Assembly assemble(const project::Schema& schema, const analysis::UnitGraph& graph);

// What a block or a group says to the outside.
struct Formula {
  struct Give {
    std::size_t part = 0;
    const project::Give* give = nullptr;
  };
  struct Need {
    std::size_t part = 0;
    const project::Need* need = nullptr;
    Met met = Met::Nobody;
  };
  std::string scope;
  std::vector<Give> gives;  // what the outside relies on
  std::vector<Need> needs;  // what nothing inside meets
  int parts = 0, without = 0;  // how many parts there are, how many have no formula yet
  std::string hash;            // of what it says, not of who says it: the same when the parts are divided otherwise
};
Formula formula_of(const Assembly& a, std::string_view scope);
std::string to_text(const Assembly& a, const Formula& f);

// fog: nothing is known but the code | stub: a part without a formula | carded | verified: half of what it gives to others is
// checked by a test | human: somebody confirmed all of it.
std::string state_of(const PartNode& p);

}  // namespace kk::guarantees
