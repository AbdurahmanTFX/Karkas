#pragma once
// How a project is built, run and tested, by its languages (docs/adr/0129): the kinds of build a person chooses from, the one its files show, and
// the choice written down. project.ksl names it (`build meson`), karkas.toml holds the commands, which anybody may change.
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::project {
struct Config;
struct Project;
}  // namespace kk::project

namespace kk::edit {

// A file of a project that says it has this build: its name, "*.csproj", "tests/*.bats"; `says`: what it must hold besides ("sdk: flutter").
struct BuildMark {
  std::string file, says;
};

struct BuildKind {
  std::string id;    // the word behind `build` in project.ksl: "cargo", "gradle"
  std::string name;  // "Cargo", "Gradle"
  std::string build, run, test;  // the commands of karkas.toml, "" = none
  std::vector<BuildMark> marks;
  std::string file = {};  // what it cannot do without, where that is not the first of the marks: package.json beside a yarn.lock
  std::vector<BuildMark> tests = {};  // what its tests need, where nothing but them says that a project has it
};

inline constexpr std::string_view kCmakeKind = "cmake";  // Karkas builds it without a command: the CMakeLists.txt of the project, else one it writes
inline constexpr std::string_view kOwnKind = "own";      // commands of the person's own

// Of a language, its usual one first. A word that is no language has none.
std::vector<BuildKind> build_kinds(std::string_view lang);
// As the files of the project want it: gradlew in place of gradle, no command for a script package.json does not have, for a target the Makefile
// does not have.
std::vector<BuildKind> build_kinds(std::string_view lang, const std::filesystem::path& root);
// The one whose files lie in the project.
std::optional<BuildKind> found_build(const std::filesystem::path& root, std::string_view lang);
// The same where its program is installed, which nobody was asked about: for a new project.
std::optional<BuildKind> ready_build(const std::filesystem::path& root, std::string_view lang);
// The file the kind needs and the project has not, "" when nothing is missing: "meson.build".
std::string missing_file(const BuildKind& kind, const std::filesystem::path& root);
// What the project has now: the id of a kind, kOwnKind for commands of no kind, "" when nothing is chosen.
std::string present_build(const project::Project& p, const project::Config& cfg, const std::filesystem::path& root);

// Writes the kind into project.ksl and its commands into karkas.toml, or nothing at all. Commands of the person's own are kept beside them as
// comments ("# own (cpp): ..."), and kOwnKind brings them back; without such a comment it leaves the commands that are there.
VoidResult choose_build(const std::filesystem::path& root, std::string_view lang, std::string_view kind);
// What waits for the file of its build, once that is there: a command Karkas wrote before gives way to the one that fits, a new project gets
// its build. True when a command is another one now. What a person wrote is never changed.
Result<bool> fit_build(const std::filesystem::path& root);
// Writes `lang` of project.ksl, the first one is the main one; "auto" leaves it to the code. Commands that came from a kind of the language before
// give way to those of the new one, commands of the person's own stay. No file of the code is touched.
VoidResult choose_languages(const std::filesystem::path& root, const std::vector<std::string>& langs);

}  // namespace kk::edit
