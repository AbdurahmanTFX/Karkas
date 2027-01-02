#pragma once
// The command lines of tests, word by word (docs/adr/0099, 0100).
#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/process.hpp"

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

// `cmake --build build && ctest -j4`: a call of ctest is its end, which takes more words.
bool ends_in_ctest(const std::string& command);
// Whatever else the command calls (`ctest; echo done`, `timeout 50 ctest | cat`), the tests it runs are those of ctest. The root says whether
// `make test` is of a Makefile of the project.
bool only_ctest(const std::filesystem::path& root, const std::string& command);
// The name of a file says that it holds tests, as pytest and node look for them: test_ring.py, ring.test.js, ring.spec.ts, ring_test.go.
bool names_test(const std::string& path);
// Whether pytest is what the command starts and this machine has none. A shell says it with its exit code, Python in words;
// cmd.exe says it in the language of the system.
bool no_pytest(const std::string& command, const base::RunResult& r);
// `pytest` alone finds only the modules beside the test. With this it finds those of the root as well, as `python -m pytest`, unittest and the
// tests Karkas runs without pytest do: the same test passes on every computer.
void modules_from_root(const std::filesystem::path& root, const std::string& command, std::map<std::string, std::string>& env);

}  // namespace kk::build
