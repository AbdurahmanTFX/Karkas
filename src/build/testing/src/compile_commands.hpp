#pragma once
// compile_commands.json: how the project's own build compiles each file, for a check of single files without the build (ADR 0028).
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "kk/project/config.hpp"

namespace kk::build {

namespace fs = std::filesystem;

struct CompileCommand {
  fs::path dir;  // where it runs
  std::vector<std::string> argv;  // empty: not known
};
using CompileCommands = std::map<fs::path, CompileCommand>;  // by file, absolute

// compile_commands.json of the project's own build: [project] compile_commands, the project root, the
// build folder, or a folder right under it (a preset's binary dir, build/linux).
std::optional<fs::path> find_compile_commands(const fs::path& root, const project::Config& cfg);
std::optional<CompileCommands> read_compile_commands(const fs::path& file);
std::optional<CompileCommands> parse_compile_commands(const std::string& text);
// The words of a command, as a shell splits them: blanks separate, quotes group, a backslash escapes.
std::vector<std::string> split_words(const std::string& command);

// The compile command of a file without its outputs (object, dependency file): -fsyntax-only checks
// the file, its warnings included, and writes nothing.
std::vector<std::string> syntax_only(const std::vector<std::string>& argv);
// The same for a file the build does not compile, by the command of one it does compile (`like` of `its_file`), with these folders for
// its includes besides.
std::vector<std::string> syntax_only_like(const CompileCommand& like, const fs::path& its_file, const fs::path& file, const std::vector<fs::path>& includes);

}  // namespace kk::build
