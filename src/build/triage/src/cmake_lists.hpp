#pragma once
// What the CMakeLists.txt of a project says of its targets: the files they compile, the folders their headers are looked for in, what they link
// (docs/adr/0121). It is read, not run: every branch of an if() counts, and what only CMake knows is marked as open.
#include <cstddef>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace kk::build {

struct CmakeWord {
  std::string text;      // without its quotes
  std::size_t from, to;  // in the text of the list, the quotes included
};
struct CmakeCommand {
  std::string name;  // in small letters
  std::vector<CmakeWord> words;
  std::size_t from, to;  // from its name to behind its ')'
};
std::vector<CmakeCommand> cmake_commands(const std::string& text);

// A command that names files or folders of a target. Not one under a condition: what is added there is not always there.
struct CmakePlace {
  std::filesystem::path list, dir;  // paths in it are from `dir`: a list that another one includes speaks from there
  CmakeCommand command;
};

struct CmakeTarget {
  std::string name, written;  // `written` as the list has it: ${PROJECT_NAME}
  bool program = false;
  std::filesystem::path list, dir;  // where it is made, and what its paths are from
  std::size_t behind = 0;         // behind the command that makes it, or behind the if() around that
  bool maybe = false;             // it is made under a condition
  std::set<std::filesystem::path> files, includes;  // absolute
  std::set<std::string> links;
  bool open_includes = false;     // a folder among them that only CMake knows
  std::vector<CmakePlace> sources_at, includes_at;
};

struct CmakeProject {
  std::vector<CmakeTarget> targets;
  std::map<std::filesystem::path, std::string> lists;  // every list that was read, with its text
};
// From <root>/CMakeLists.txt on, with the lists it adds and includes. `instead`: texts to read in place of the files.
CmakeProject read_cmake(const std::filesystem::path& root, const std::map<std::filesystem::path, std::string>& instead = {});

}  // namespace kk::build
