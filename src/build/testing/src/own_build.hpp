#pragma once
// What the build of a project that has one of its own says about single blocks (bugs.txt 32, 34, 44). Such a build passes or fails as a
// whole: a block whose files no target compiles passed with it, and a block without a fault failed with the others.
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "compiled.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/base/error.hpp"
#include "kk/build/runner.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

class OwnBuild {
 public:
  OwnBuild(const project::Schema& schema, const std::vector<analysis::CodeFile>& files, Compiled compiled, Patience patience);

  // The blocks a failed build names: whose files it could not compile, whose files its errors are in, who uses a function that is nowhere, and
  // who promises it in its api/.
  [[nodiscard]] std::set<std::string> named(const BuildResult& build) const;

  struct Alone {
    std::set<std::string> ok, broken;   // of the blocks asked for: every file compiles, one does not
    std::set<std::string> outside;      // blocks of the project with code of which no target compiles a file: the program is without them
    std::set<std::string> to_tell;      // those of them that were asked for or are inside of what was; all when nothing was named
    std::set<std::string> unknown;      // the same of blocks nobody can say it of: the build does not show what it compiles
    std::string log;
    std::string cut;                    // why a compiler was ended before its end
  };
  // Compiles the files of `blocks` one by one, without an object. After a build that passed only those it left out: `after_failure` says
  // that it did not, and then nobody knows which it came to. Nothing is compiled when it is not known how the build does it.
  [[nodiscard]] bool by_cmake() const { return compiled_.cmake; }
  Result<Alone> compile(const std::vector<std::string>& blocks, bool after_failure) const;

 private:
  [[nodiscard]] std::string owner(const std::string& named) const;  // of a path from the project root, or of a name only one file has
  [[nodiscard]] std::vector<std::string> sources_of(const std::string& block) const;
  [[nodiscard]] bool included(const std::string& file) const;  // by another file, which compiles it

  const project::Schema& schema_;
  const std::vector<analysis::CodeFile>& files_;
  Compiled compiled_;
  Patience patience_;
};

}  // namespace kk::build
