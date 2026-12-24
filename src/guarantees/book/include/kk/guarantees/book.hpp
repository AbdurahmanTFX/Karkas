#pragma once
// The formulas of one project at hand (docs/adr/0095): read from its index, asked by the commands, the MCP server, the agents
// and the window. The answers are text short enough for an agent.
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/units.hpp"
#include "kk/base/error.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/guarantees/search.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {
class Index;
}

namespace kk::guarantees {

class Book {
 public:
  Book(project::Schema schema, analysis::UnitGraph graph);
  Book(const Book&) = delete;
  Book& operator=(const Book&) = delete;
  // From an index that was brought up to date with `analyzer`: no file is analyzed again.
  static Result<std::unique_ptr<Book>> open(analysis::Index& idx, analysis::ICodeAnalyzer* analyzer);

  [[nodiscard]] const project::Schema& schema() const { return schema_; }
  [[nodiscard]] const analysis::UnitGraph& graph() const { return graph_; }
  [[nodiscard]] const Assembly& assembly() const { return assembly_; }
  // What the search ranks, one a part; a part behind its code is "stale".
  [[nodiscard]] const std::vector<Subject>& subjects() const { return subjects_; }
  [[nodiscard]] const std::vector<Behind>& behind() const { return behind_; }
  [[nodiscard]] const Behind* behind(std::size_t part) const;
  [[nodiscard]] int marked() const;  // parts with a formula

 private:
  project::Schema schema_;
  analysis::UnitGraph graph_;
  Assembly assembly_;
  std::vector<Behind> behind_;
  std::vector<Subject> subjects_;
};

// The part "lib.fse:table"; the block alone when it is one part. The error names the parts there are.
Result<std::size_t> part_named(const Assembly& a, std::string_view id);

// Which parts have a formula, which are behind their code, what nobody meets.
std::string overview_text(const Book& b);
// What the project (""), a group, a block or a part ("lib.fse:table") guarantees and relies on. Guarantees by name
// ("lib.fse:table.G1, lib.read:frame.G2"): who relies on them and what has to be looked at again when all of them change.
Result<std::string> card_text(const Book& b, std::string_view what);

struct FindOptions {
  std::string profile = "v1.1";  // or "legacy"
  std::size_t top = 12;
  bool json = false;
  std::string why = {};  // a part or a block: why it is found or not, in place of the rows
};
// The parts whose guarantees answer a task: "repair: decodes(block) @multithread; reports(error, user)", or JSON.
Result<std::string> find_text(const Book& b, std::string_view task, const FindOptions& o = {});
// The code of a part with what the parts around it guarantee; `budget` in tokens, 0 = everything.
Result<std::string> slice_text(const Book& b, std::string_view part, int budget = 0);
// The words claims are made of: predicates, types, conditions, areas, rules. `about`: those with it in the name or the
// description, and what they are kinds and parts of.
std::string words_text(const project::Words& words, std::string_view about = {});

}  // namespace kk::guarantees
