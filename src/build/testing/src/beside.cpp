#include "beside.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "commands.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/build/testing.hpp"
#include "kk/build/usual.hpp"
#include "kk/edit/init.hpp"
#include "kk/project/lang.hpp"

namespace kk::build {

namespace fs = std::filesystem;

namespace {

// The languages whose files of tests a command can be given.
std::set<std::string> runs(const fs::path& root, const std::string& command) {
  if (const auto usual = usual_tests(root, command, {})) {
    return usual->script == "python_tests.py" ? std::set<std::string>{"python"} : std::set<std::string>{"javascript", "typescript"};
  }
  const auto words = words_of(command);
  if (words && words->size() > 1 && program_of(words->front().text) == "go" && (*words)[1].text == "test") return {"go"};
  return {};
}

// "2 failed, 3 passed in 0.1s" of pytest, "# pass 3" and "ℹ fail 1" of node. Nothing where the output has no such line.
std::optional<Counts> counted(const std::string& output) {
  static const std::regex pytest(R"((\d+) (passed|failed|errors?|not run)\b)");
  static const std::regex node(R"(^(?:#|\xe2\x84\xb9) (pass|fail|cancelled) (\d+)$)");
  std::optional<Counts> out;
  for (const auto& line : base::split(output, '\n')) {
    std::smatch m;
    if (std::regex_match(line, m, node)) {
      if (!out) out.emplace();
      const int n = std::stoi(m[2].str().substr(0, 9));
      out->total += n;
      if (m[1] == "pass") out->pass += n;
      continue;
    }
    if (!std::regex_search(line, m, pytest)) continue;
    out.emplace();  // the last such line is the sum
    for (std::sregex_iterator it(line.begin(), line.end(), pytest), end; it != end; ++it) {
      const int n = std::stoi((*it)[1].str().substr(0, 9));
      out->total += n;
      if ((*it)[2] == "passed") out->pass += n;
    }
  }
  return out && out->total > 0 ? out : std::nullopt;
}

}  // namespace

bool BesideTests::ok() const {
  return cut.empty() && std::ranges::all_of(blocks, [](const BlockTests& b) { return b.failures.empty(); });
}

bool all_beside(const std::vector<analysis::CodeFile>& files, const std::vector<std::string>& blocks) {
  return !blocks.empty() && std::ranges::all_of(blocks, [&](const std::string& id) { return analysis::without_headers(files, id); });
}

Result<BesideTests> tests_beside(const project::Schema& schema, const project::Config& cfg, const std::vector<analysis::CodeFile>& files,
                                 const std::vector<std::string>& asked, const Patience& patience) {
  BesideTests out;
  // ctest runs what CMake built, whatever calls it.
  const auto said = ends_in_ctest(cfg.test_command) ? std::string() : cfg.test_command;
  std::map<std::pair<std::string, std::string>, std::vector<std::string>> tests;  // block and language -> its files of tests
  for (const auto& b : schema.blocks) {
    if (!analysis::without_headers(files, b.id)) continue;  // beside C++ a file of Python is as well something its tests read
    if (!asked.empty() && std::ranges::none_of(asked, [&](const std::string& a) { return project::Schema::is_under(a, b.id); })) continue;
    for (const bool by_name : {true, false}) {
      bool any = false;
      for (const auto& f : files) {
        const auto* lang = f.block == b.id && f.role == "test" && (!by_name || names_test(f.path)) ? project::language_of(f.path) : nullptr;
        if (lang == nullptr || lang->id == "cpp") continue;
        tests[{b.id, lang->id}].push_back(f.path);
        any = true;
      }
      if (any) break;  // some say by their names that they are tests: the others help them
    }
  }
  if (tests.empty()) return out;
  const auto own = runs(schema.root, said);
  std::map<std::string, BlockTests> found;
  std::set<std::string> unknown, left;  // left: for the project's own command, which runs them all at once
  const auto go_on = [&](const std::string& command, const std::string& block) -> Result<void> {
    auto o = patient(base::shell_argv(command), schema.root, patience);
    auto r = base::run(o);
    if (!r) return std::unexpected(r.error());
    if (no_pytest(command, *r)) {
      if (const auto plain = without_pytest(schema.root, command); !plain.empty()) {
        o.argv = base::shell_argv(plain);
        r = base::run(o);
        if (!r) return std::unexpected(r.error());
      }
    }
    out.cut = r->cut;
    const auto failed = r->ok() ? std::vector<BlockTests>{} : failed_tests_by_block(r->output, files);
    if (!r->ok()) out.log += fmt::format("{}: {}\n", command, r->cut.empty() ? fmt::format("FAILED (exit {})", r->exit_code) : "NOT FINISHED: " + r->cut) + compress_test_output(r->output);
    const auto whole = fmt::format("unit: {} failed (exit {})", command, r->exit_code);
    if (block.empty()) {  // it counts nothing: each block passes as one, or what failed is known
      for (const auto& id : left) {
        auto& t = found[id];
        if (const auto mine = std::ranges::find(failed, id, &BlockTests::block); mine != failed.end()) t.failures = mine->failures;
        else if (!r->ok() && failed.empty()) t.failures = {whole};
        t.unit = t.failures.empty() ? Counts{1, 1} : Counts{0, static_cast<int>(t.failures.size())};
      }
      return {};
    }
    auto& t = found[block];
    const auto sum = counted(r->output).value_or(Counts{r->ok() ? 1 : 0, 1});
    t.unit.pass += sum.pass;
    t.unit.total += sum.total;
    if (r->ok()) return {};
    const auto mine = std::ranges::find(failed, block, &BlockTests::block);
    if (mine != failed.end()) t.failures.insert(t.failures.end(), mine->failures.begin(), mine->failures.end());
    else t.failures.push_back(whole);
    return {};
  };
  for (const auto& [of, names] : tests) {
    const auto& [block, lang] = of;
    std::string command;
    if (own.contains(lang)) {
      command = tests_in(schema.root, said, names);
    } else if (!said.empty() && own.empty()) {
      left.insert(block);
      continue;
    } else if (const auto usual = edit::usual_commands(lang).test; runs(schema.root, usual).contains(lang)) {
      std::error_code ec;
      if (lang != "go" || fs::is_regular_file(schema.root / "go.mod", ec)) command = tests_in(schema.root, usual, names);
    }
    if (command.empty()) {
      unknown.insert(block);
      continue;
    }
    if (auto r = go_on(command, block); !r) return std::unexpected(r.error());
    if (!out.cut.empty()) break;
  }
  if (!left.empty() && out.cut.empty()) {
    if (auto r = go_on(said, ""); !r) return std::unexpected(r.error());
  }
  for (auto& [id, t] : found) {
    t.block = id;
    out.blocks.push_back(std::move(t));
  }
  out.unknown.assign(unknown.begin(), unknown.end());
  return out;
}

}  // namespace kk::build
