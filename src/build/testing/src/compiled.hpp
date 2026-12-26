#pragma once
// Which files a build compiles, and how (docs/adr/0121). A CMake that Karkas runs writes it down; a command of the project's own
// ([project] build_command) is asked in the way of its program: what it left in its build tree, what make and ninja would do for a file that
// changed, which files a compiler is called with, which object files are there. Nothing is built or configured for it.
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "compile_commands.hpp"
#include "kk/build/runner.hpp"
#include "kk/project/config.hpp"

namespace kk::build {

struct Compiled {
  CompileCommands commands;       // an empty argv: it is compiled, and how is not known
  fs::path tree;                  // where the build writes files of its own, as those that take several sources together
  std::set<std::string> objects;  // the sources, from the project root, an object file is there of
  bool all = false;               // a source that is in neither of them is not in the program
  bool cmake = false;             // CMakeLists.txt is what names them
};

// Of a build with CMake that Karkas ran in `tree`.
Compiled compiled_in(const fs::path& tree);
// Of the project's own `command` that ended as `build`; `sources` are the C and C++ files of the project, from its root.
Compiled compiled_by(const fs::path& root, const project::Config& cfg, const std::string& command, const BuildResult& build,
                     const std::vector<std::string>& sources, const Patience& patience);

// The compiler calls among the lines of a text (a command, a script, what make prints), run from `dir`.
struct CompilerCalls {
  CompileCommands commands;
  bool whole = true;  // the text has nothing else that may compile a file, and no name in it that only a shell knows
};
CompilerCalls compiler_calls(const std::string& text, fs::path dir);

}  // namespace kk::build
