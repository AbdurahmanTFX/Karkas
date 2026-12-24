#pragma once
// The writer of formulas (docs/adr/0095): parts, guarantees and needs go into the cards, new words into words.ksl, always
// with the hashes of the code they were written for. Nothing is written that does not pass the checks.
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/error.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/guarantees/parts.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/words.hpp"

namespace kk::edit {

struct GiveDraft {
  std::string id;                     // "G2" changes the one that is there; "": the same claim keeps its identifier, another gets a new one
  std::string claim;                  // "builds(fse_table) @multi_block"
  bool inner = false;                 // how it works inside, nothing a caller relies on
  std::vector<std::string> evidence;  // functions of the part; empty: as before
  std::string rely;                   // what it rests on, by identifier or by the claim itself; "" = every need of the part
  std::string doubt;
  std::string source;                 // "requirement": the evidence is a document or an `inv` line; "": the code
};
struct NeedDraft {
  std::string id, claim, by;
};

// What somebody says about a part: all of it, or only what a change made different.
struct FormulaDraft {
  bool whole = true;                 // what is not named is dropped; false: it stays
  std::vector<GiveDraft> gives;
  std::vector<NeedDraft> needs;
  std::vector<project::Word> words;  // types and conditions the dictionary lacks; only those the formula uses are written
  std::vector<project::Area> areas;  // areas it lacks
  std::vector<std::string> defines, implements;  // areas of the block, added to those on the card
  std::vector<std::string> holds;    // "G1": looked at, still true
  std::vector<std::string> gone;     // "G3", "A1"
};
// {"gives": [{"id", "claim", "inner", "evidence", "rely", "doubt", "source"}], "needs": [{"id", "claim", "by"}],
//  "words": [{"name", "kind": "type|cond|area", "is", "of", "not", "text"}], "defines": [], "implements": [], "holds": [],
//  "gone": [], "whole": true}. A list may be one string with commas, a claim without anything else a string.
Result<FormulaDraft> draft_from_json(const nlohmann::json& j);

struct MarkResult {
  std::vector<std::string> problems;             // what is wrong; nothing was written when there is one
  std::vector<std::string> added, changed, gone;  // "G3", "A1"
  std::vector<std::string> words;                // new in words.ksl
  std::vector<std::string> notes;                // needs nobody meets, words that look alike
  guarantees::Delta delta;                       // what it means for the others
};
std::string to_text(const MarkResult& r);

// Who says that a guarantee holds: a model that read the code, tests that passed, a human.
enum class Says { Code, Test, Human };

// Writes the formulas of one project. It holds the cards and the graph of the code; every write goes to the disk and into
// what it holds, so the marks of several parts can follow each other. A card somebody else changed meanwhile is read again.
class Marks {
 public:
  // Hold: nothing goes to the disk and nothing is read from it again, for whoever wants to know what would come of it.
  enum class Disk { Write, Hold };
  Marks(project::Schema schema, analysis::UnitGraph graph, Disk disk = Disk::Write);
  Marks(const Marks&) = delete;
  Marks& operator=(const Marks&) = delete;

  [[nodiscard]] const project::Schema& schema() const { return *schema_; }
  [[nodiscard]] const analysis::UnitGraph& graph() const { return *graph_; }
  [[nodiscard]] const guarantees::Assembly& assembly() const { return assembly_; }

  // The parts of a leaf: proposed when it has none, kept when it has some. A part that is not behind stays so when functions
  // left it. `split`: what grew too large is divided.
  Result<guarantees::Division> divide(std::string_view block, bool split = true);
  Result<MarkResult> write_formula(std::string_view part, const FormulaDraft& d);  // "lib.fse:table"
  // The guarantees `ids` ("G1"), or the whole formula when there are none, hold for the code as it is now.
  Result<MarkResult> still_holds(std::string_view part, const std::vector<std::string>& ids, Says says);
  // The formula of a part goes, with its proofs and the areas of a card that is one part; the part and the words stay.
  VoidResult forget(std::string_view part);
  // Functions that only got another name get it on the cards too.
  Result<std::vector<guarantees::Rename>> carry_renames();
  // `ref` "lib.fse:table.G1": a test checks it; the share of the small wrong changes its tests notice, and `all` that any test of the block
  // notices: they decide whether it is trusted by its tests (project::tests_vouch).
  VoidResult add_proof(std::string_view ref, const std::string& test);
  VoidResult set_kill(std::string_view ref, double kill, double all);

 private:
  // The part with this identifier, after its card and the dictionary were read again if somebody changed them.
  Result<std::size_t> part_at(std::string_view id);
  Result<project::Block*> card(std::string_view block);
  Result<project::Give*> give_at(std::string_view ref);
  // Puts a changed copy of the cards in the place of the held one and writes `block` when it says something else.
  VoidResult take(std::unique_ptr<project::Schema> next, std::string_view block);

  Disk disk_;
  std::unique_ptr<project::Schema> schema_;
  std::unique_ptr<analysis::UnitGraph> graph_;
  guarantees::Assembly assembly_;
};

// The formulas as cards of JSON (karkas.spec.card/1.1, one a part), for programs that read them.
nlohmann::json cards_to_json(const guarantees::Assembly& a);
struct ImportResult {
  std::vector<std::string> written;   // parts
  std::vector<std::string> problems;  // "lib.fse: ..."; the others are written
};
// Cards of that form, or an object {"cards": [...], "concepts": {...}}: a card names a block or a part of it, the evidence as
// functions or as lines of a file. `concepts` are the words: {"fse_table": {"kind", "is_a", "part_of", "disjoint_with", "desc"}}.
ImportResult import_cards(Marks& marks, const nlohmann::json& j);

}  // namespace kk::edit
