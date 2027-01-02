#pragma once
// How the project's own build compiles each file, for a check of single files without the build (ADR 0028). compile_commands.json is read by
// analysis.commands.
#include <filesystem>
#include <string>
#include <vector>

#include "kk/analysis/commands.hpp"

namespace kk::build {

namespace fs = std::filesystem;

using analysis::CompileCommand;
using analysis::CompileCommands;
using analysis::find_compile_commands;
using analysis::parse_compile_commands;
using analysis::read_compile_commands;
using analysis::split_words;

// The compile command of a file without its outputs (object, dependency file): -fsyntax-only checks
// the file, its warnings included, and writes nothing.
std::vector<std::string> syntax_only(const std::vector<std::string>& argv);
// The same for a file the build does not compile, by the command of one it does compile (`like` of `its_file`), with these folders for
// its includes besides.
std::vector<std::string> syntax_only_like(const CompileCommand& like, const fs::path& its_file, const fs::path& file, const std::vector<fs::path>& includes);

}  // namespace kk::build
