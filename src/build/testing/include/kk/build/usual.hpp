#pragma once
// Projects whose tests Karkas lists and runs one at a time by itself (docs/adr/0096): pytest, unittest, node --test. Those of
// Python also all at once where pytest is not installed (docs/adr/0099).
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace kk::build {

struct UsualTests {
  std::string script;   // of templates/evidence that does it
  std::string program;  // what runs the script, a piece of a command: "uv run python", "node --import ./setup.js"
  std::string args;     // which tests are meant, as the command of the project says it
};
// By the command that runs all tests ([test] command), by package.json, by the languages when neither says anything. None:
// another kind of project, or a command that does more than testing.
std::optional<UsualTests> usual_tests(const std::filesystem::path& root, const std::string& command, const std::vector<std::string>& langs);

}  // namespace kk::build
