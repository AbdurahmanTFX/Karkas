#pragma once
// The questions about a project (7.3) answered from its index as compact KSL text: for models, the terminal and the GUI.
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/error.hpp"

namespace kk::analysis {

inline constexpr std::size_t kNowBytes = 3000;  // the digest of Index::now()

struct ViewOptions {
  bool show_use = false;  // include use links and shared blocks on L0/L1 (3.7)
};

// Cheap to make: a name for an index where one asks, `Views(idx).overview()`.
class Views {
 public:
  explicit Views(Index& index) : idx_(index) {}

  std::string overview(const ViewOptions& o = {});
  // Where the work stands (ADR 0087): goal, state, tickets, decisions, what was tried, the next step, the blocks; for
  // a chat that starts anew. Made without a model from the last update() and .karkas/now.ksl, at most kNowBytes: what
  // can be asked for again (the blocks, what is closed) gives way first, then the oldest lines. beside_overview: for a
  // reader who has overview() too, the goal and the blocks are left out.
  std::string now(bool beside_overview = false);
  // The definitions of `name` in the code of a block and the blocks inside it, with file and lines (ADR 0088); an empty name
  // lists what the block defines, by file; of a box of uncut code its folders, and with a folder as the name what the files in it
  // define. An unknown name is an error that names what there is.
  Result<std::string> code_of(std::string_view block, std::string_view name);
  Result<std::string> view(std::string_view block, int level, const ViewOptions& o = {});
  Result<std::string> children(std::string_view block);
  Result<std::string> neighbors(std::string_view block, std::string_view kind = "",
                                    std::string_view dir = "both");
  Result<std::string> dependents(std::string_view block);
  Result<std::string> path(std::string_view from, std::string_view to);
  Result<std::string> writers(std::string_view portref);
  Result<std::string> readers(std::string_view portref);
  std::string by_thread(std::string_view thread);
  std::string search(std::string_view text, int limit = 10);
  // Blocks that probably hold a symptom, ranked by its words found in block ids, purposes, file
  // names and code symbols (camelCase/snake_case split, light stemming); with files and the
  // matching symbols at file:line. One call instead of overview + view chains (docs/adr/0017).
  std::string locate(std::string_view text, int limit = 5);
  Result<std::string> history(std::string_view block, int n = 10);
  Result<std::string> status(std::string_view block = "");
  std::string probes(std::string_view target = "");
  std::string drift(std::string_view block = "");
  // What breaks when a block (with everything inside it) or the links between two blocks are removed
  // (ADR 0053): `target` is a block id, or "a->b" for the links from a's subtree to b's subtree, `kind`
  // limits those to one kind. A dry run: the schema of the update() before is checked as it would be
  // after the change — the KSL checks and, with an analyzer, D01–D13 — and only the new issues are
  // shown, with the links that are cut, the code outside that still uses a removed block and the
  // change diff that removes it. Nothing is written.
  Result<std::string> removal_impact(std::string_view target, std::string_view kind = "",
                                         ICodeAnalyzer* analyzer = nullptr);

  // The leaves that depend on the api of a block.
  std::vector<std::string> dependent_blocks(std::string_view block);

 private:
  Index& idx_;
};

}  // namespace kk::analysis
