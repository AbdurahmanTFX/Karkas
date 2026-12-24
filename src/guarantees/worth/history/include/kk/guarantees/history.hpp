#pragma once
// What the commits of a project changed, and what it costs to look at that again (docs/adr/0095): the whole block, its narrow
// parts, or only the functions that changed. Read with git, no model is asked.
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/base/error.hpp"
#include "kk/guarantees/assembly.hpp"

namespace kk::guarantees {

struct Commit {
  struct File {
    std::string before, after;            // paths from the root of the project; "" = it was not there, it is gone
    std::string text_before, text_after;
  };
  std::string id, title;
  std::vector<File> files;  // code only; a file that only moved is left out
};
// The last `most` commits that are no merges, the newest first. `range` as git takes it ("v1.0..HEAD"); "" = all there is.
Result<std::vector<Commit>> commits_of(const std::filesystem::path& root, int most, const std::string& range = {});

struct Touched {
  std::vector<std::size_t> units;    // functions of `now` whose code the commit changed
  std::vector<std::size_t> parts;    // the parts they are in, and that of a file with one part only
  std::vector<std::string> blocks;   // these, and the blocks of the files
  std::vector<std::string> outside;  // files that belong to no block
  int gone = 0;                      // changed functions `now` does not have
};
// `now` need not be the state right after the commit: a file that moved since is found by the names of its functions.
Touched touched_by(const Assembly& now, const Commit& c, analysis::ICodeAnalyzer& analyzer);

struct Cost {
  std::string commit, title;
  int blocks = 0, parts = 0, functions = 0;
  long long by_block = 0, by_part = 0, by_function = 0;  // tokens: code with the heads of what is around it
};
struct Replay {
  std::vector<Cost> costs;  // of the commits that changed code of a block, the newest first
  int without_code = 0;     // the others
};
// Blocks that are not divided yet are divided for it as the program would. The formulas are left out: what is compared is how
// much code has to be read.
Replay replay(const Assembly& now, const std::vector<Commit>& commits, analysis::ICodeAnalyzer& analyzer);
std::string to_text(const Replay& r);

}  // namespace kk::guarantees
