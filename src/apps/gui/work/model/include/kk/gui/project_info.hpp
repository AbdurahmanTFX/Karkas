#pragma once
// What the project window shows of the project (docs/adr/0082): its card (project.ksl), and the commands of
// karkas.toml that build, run and test it, with what each one does when it is left empty. No window needed.
#include <filesystem>
#include <string>
#include <vector>

#include "kk/edit/builds.hpp"

namespace kk::project {
struct Config;
}

namespace kk::gui {

struct ProjectInfo {
  std::string name, idea;
  std::string lang;                     // `lang` of project.ksl as written: "python", "javascript html css", "auto"
  std::vector<std::string> langs;       // its words, each language by its id: "cpp", "html", "auto"; the first one is the main one
  std::vector<std::string> lang_names;  // "C/C++", "Python"; none for auto and notes
  std::vector<std::string> rules;
  bool cpp = false;        // C/C++ is one of its languages
  bool auto_lang = false;  // lang auto: the code of the blocks settles it at the first build (ADR 0079)
  bool notes = false;      // a notes project: nothing is built or run
  std::vector<edit::BuildKind> kinds;  // of the main language, as the files of the project want them
  std::string build;       // edit::present_build: the id of one of them, "own", "" = nothing is chosen
  std::string missing;     // a file this build needs and the project has not
  bool own_cmake = false;  // built by a CMakeLists.txt Karkas did not generate (ADR 0016)
  bool generated = false;  // Karkas writes the CMake: C/C++ in blocks of its own
  std::string error;       // project.ksl could not be read: why
};
ProjectInfo read_project_info(const std::filesystem::path& root);

// What Karkas does when a command is not set in karkas.toml (testing.cpp, run.cpp).
enum class WhenEmpty {
  GeneratedBuild,  // C++: Karkas generates CMakeLists.txt and builds it in build_dir
  OwnCmake,        // the project's own CMakeLists.txt, built in build_dir
  NothingToBuild,  // a language without a build step
  NeedsCommand,    // imported C/C++ code without CMake: nothing compiles it
  EntryProgram,    // the program of the entry block that Karkas's CMake builds
  NoProgram,       // nothing named: Run asks for the program (or takes the only one built, ADR 0079)
  GeneratedTests,  // the doctest tests Karkas generates, by ctest
  Ctest,           // ctest in the build folder
  NoTests,         // no tests run
  SettledFirst,    // lang auto: the code settles the language, and its usual commands, at the first build
};

struct CommandField {
  std::string section, key;  // in karkas.toml: [project] build_command
  std::string value;         // as karkas.toml sets it, "" = not set
  WhenEmpty when_empty = WhenEmpty::NothingToBuild;
  std::string example;  // what the field shows while empty: the command of the build, else what is usual for the language
};
// Build, run, tests: in that order.
std::vector<CommandField> command_fields(const ProjectInfo& p, const project::Config& cfg);

}  // namespace kk::gui
