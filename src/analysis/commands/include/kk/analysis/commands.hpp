#pragma once
// compile_commands.json: how the project's own build compiles each C and C++ file, and what that says of the code (docs/adr/0028, 0133).
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kk/project/config.hpp"

namespace kk::analysis {

struct CompileCommand {
  std::filesystem::path dir;      // where it runs
  std::vector<std::string> argv;  // empty: not known
};
using CompileCommands = std::map<std::filesystem::path, CompileCommand>;  // by file, absolute

// compile_commands.json of the project's own build: [project] compile_commands, the project root, the build folder, or a folder right
// under it (a preset's binary dir, build/linux), of these the one written last.
std::optional<std::filesystem::path> find_compile_commands(const std::filesystem::path& root, const project::Config& cfg);
// One command for each file, that of the release build where there are several. Nothing where the text is no such list; an entry that says
// no file or no command is left out.
std::optional<CompileCommands> read_compile_commands(const std::filesystem::path& file);
std::optional<CompileCommands> parse_compile_commands(const std::string& text);
// The words of a command, as a shell splits them: blanks separate, quotes group, a backslash escapes.
std::vector<std::string> split_words(const std::string& command);

// "cpp" of ring.cpp and ring.hpp, "c" of ring.c, "" of ring.h: the name does not say it.
std::string language_by_name(const std::filesystem::path& file);

// What a command tells the compiler of the file it compiles.
struct Told {
  std::string lang;                            // "c" or "cpp", "" = it does not say
  std::vector<std::filesystem::path> quoted;   // -iquote, absolute
  std::vector<std::filesystem::path> folders;  // -I, then -isystem, then -idirafter: the order the compiler looks in
  std::map<std::string, std::string> macros;   // -D, without those that take arguments; "1" where no value stands
  std::set<std::string> undefined;             // -U
  std::vector<std::filesystem::path> forced;   // -include: read before the file itself
};
Told told_by(const CompileCommand& command, const std::filesystem::path& file);

// The includes of a C or C++ text as they are written: "ring.hpp" and <vector> with their signs, LIB_CONFIG_H for a macro.
std::vector<std::string> includes_in(std::string_view text);

// What the build says of a file of the project, all its commands together. Of a header it is what the files say that include it.
struct FileBuild {
  std::string lang;  // as in Told; "" also where the commands do not agree
  // An include as it is written -> the files of the project it means, from the root. None: it means a file outside of the project, or one no
  // block has. What is not here the build does not explain.
  std::map<std::string, std::vector<std::string>> includes;
  // The macros the text names that may change how it is read: without a value, with brackets, or the name of a file to include. Only those
  // that every command gives the same value.
  std::map<std::string, std::string> macros;
  bool operator==(const FileBuild&) const = default;
};
struct Source {
  std::string path;  // from the root
  std::string text;
};
// By path, of the files the build says something of. Empty without a compile_commands.json, or with one nobody can read. No branch of an #if is
// judged: a file another configuration includes is told too.
std::map<std::string, FileBuild> files_as_built(const std::filesystem::path& root, const project::Config& cfg, const std::vector<Source>& sources);

}  // namespace kk::analysis
