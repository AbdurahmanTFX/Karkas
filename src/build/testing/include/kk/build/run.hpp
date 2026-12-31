#pragma once
// "Build and run" (docs/adr/0037): which program of the target project runs and how — without a
// model. `karkas run` and the green triangle of karkas-gui use it; the build itself is
// TestService::build_program (testing.hpp).
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

struct RunTarget {
  // The program and its arguments, run from the project root: {"/bin/sh", "-c", run_command, ...} for
  // [project] run_command, {<root>/<build_dir>/<project name>, args...} for the program of the entry block,
  // {<interpreter>, <file>, args...} for a file that an interpreter runs. Empty for a page.
  std::vector<std::string> argv;
  // A web page (absolute): no program of the project runs, the browser of the desktop opens it (docs/adr/0090).
  std::filesystem::path page;
  std::string shown;     // what the human reads: the command, or the program's path from the project root
  bool command = false;  // [project] run_command
  // What runs without a run_command, from the project root: the program Karkas's generated CMake builds, the page of a
  // page project, the entry file of a script language. "" when the project has none (its own build, an imported entry,
  // no code yet): what run_command replaces.
  std::string generated;
  std::string error;  // nothing to run: why, and how to name the program
  [[nodiscard]] bool ok() const { return error.empty(); }
};

// [project] run_command when it is set (by sh -c; `args` follow it as "$@"); else the program of the entry
// block that Karkas's generated CMake builds, the page of a page project or the entry file of a script language
// (docs/adr/0090). A project with its own build names its program in run_command. A run_command that is only the name
// of a page, or of a script without the x bit, is opened or run the same way: sh would refuse it (exit code 126).
RunTarget run_target(const project::Schema& schema, const project::Config& cfg, const std::vector<std::string>& args = {});

// Of the files of an entry block, the one that starts the program: main, app, index, __main__, server, cli or the
// block's own name (in this order), else the only file an interpreter runs; "" when that does not tell.
std::string entry_script(const std::vector<std::string>& files, std::string_view block);

// Programs in the build folder, newest first, as paths from the project root: executable ELF files, without
// libraries, CMake's own programs and the test programs Karkas generates. What run_command may name.
std::vector<std::string> program_candidates(const std::filesystem::path& root, const project::Config& cfg, std::size_t max = 8);

// The only program in the build folder, or the only one named like the project; "" when there is none or a human has to choose.
std::string sole_program(const project::Schema& schema, const project::Config& cfg);

// After a build (ADR 0079): when nothing names the program (no run_command and no program of Karkas's own build)
// and the build folder holds exactly one program, or exactly one named like the project, that program becomes [project]
// run_command of karkas.toml and of `cfg`. Returns it ("" when nothing was named: no program, or more than one for the
// human to choose from).
Result<std::string> adopt_sole_program(const project::Schema& schema, project::Config& cfg);

// What `karkas run` says when nothing can be run: the reason, the programs found, the line for karkas.toml.
std::string run_target_help(const RunTarget& target, const std::vector<std::string>& candidates);

// One word for a shell: kept when it is plain, else in single quotes.
std::string shell_quote(const std::string& word);

}  // namespace kk::build
