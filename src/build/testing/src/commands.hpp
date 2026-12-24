#pragma once
// The command lines of tests, word by word (docs/adr/0099, 0100).
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kk::build {

struct Word {
  std::string text;  // without its quotes
  std::size_t from, to;
};
// Nothing: the command is more than one program with its words.
std::optional<std::vector<Word>> words_of(std::string_view command);
// "/usr/bin/pytest", "Scripts\\pytest.exe" -> "pytest"
std::string program_of(const std::string& word);
// A word for the shell of this system.
std::string quoted(const std::string& word);

// The command that runs the plain tests of Python without pytest (docs/adr/0099); "" when it cannot be made.
std::string without_pytest(const std::filesystem::path& root, const std::string& command);
// The command that runs the tests of these files and no others: that of the project with its options, without the files and folders it names
// itself; for go their folders, for unittest, which goes by folders too, the script of Karkas. "" for a command that is not of pytest,
// unittest, node --test or go test.
std::string tests_in(const std::filesystem::path& root, const std::string& command, const std::vector<std::string>& files);

}  // namespace kk::build
