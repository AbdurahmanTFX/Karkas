#include "beside.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <iterator>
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

// The sum the runner of a language writes at its end, "== 2 failed, 3 passed in 0.1s ==" of pytest (and of Karkas' own script), "# pass 3" and
// "ℹ fail 1" of node: nothing where it wrote none, no test at all where it left them all out. What the tests print is no sum: a whole line has to
// be one, and the last counts.
std::optional<Counts> counted(const std::string& lang, const std::string& output) {
  static const std::regex ansi("\x1b\\[[0-9;]*m");
  static const std::regex pytest(R"(^(?:=+ )?\d+ [a-z ]+(?:, \d+ [a-z ]+)* in \d[\d.]*s(?: \([\d:, a-z]+\))?(?: =+)?$)");
  static const std::regex part(R"((\d+) (passed|failed|errors?|not run|xpassed|xfailed)\b)");
  static const std::regex node(R"(^(?:#|\xe2\x84\xb9) (pass|fail|cancelled) (\d+)$)");
  const auto number = [](const std::string& s) { return std::stoi(s.substr(0, 9)); };
  std::optional<Counts> out;
  std::map<std::string, int> last;
  for (const auto& raw : base::split(std::regex_replace(output, ansi, ""), '\n')) {
    const std::string line(base::trim(raw));
    if (line.size() > 300) continue;  // no sum, and too much for an expression
    std::smatch m;
    if (lang != "python") {
      if (std::regex_match(line, m, node)) last[m[1].str()] = number(m[2].str());
      continue;
    }
    if (!std::regex_match(line, pytest)) continue;
    out.emplace();
    for (std::sregex_iterator it(line.begin(), line.end(), part), end; it != end; ++it) {
      const int n = number((*it)[1].str());
      out->total += n;
      if (const auto what = (*it)[2].str(); what == "passed" || what == "xpassed" || what == "xfailed") out->pass += n;  // it fails as it is said to
    }
  }
  if (!last.empty()) out = Counts{last["pass"], last["pass"] + last["fail"] + last["cancelled"]};
  return out;
}

bool has_cpp_files(const std::vector<analysis::CodeFile>& files, const std::string& block) {
  return std::ranges::any_of(files, [&](const analysis::CodeFile& f) {
    const auto* lang = f.block == block ? project::language_of(f.path) : nullptr;
    if (lang == nullptr || (lang->id != "cpp" && lang->id != "c")) return false;
    static const std::set<std::string> kCompiled = {".cpp", ".cc", ".cxx"};  // of a folder of tests CMake takes these, a header there may be their data
    return (f.role != "test" && f.role != "mock") || kCompiled.contains(fs::path(f.path).extension().string());
  });
}

}  // namespace

bool BesideTests::ok() const {
  return cut.empty() && std::ranges::all_of(blocks, [](const BlockTests& b) { return b.failures.empty(); });
}

bool ended_early(const base::RunResult& r) { return r.ok() && !counted("python", r.output); }

bool all_skipped(const fs::path& root, const std::string& command, const base::RunResult& r) {
  const auto langs = runs(root, command);
  if (!r.ok() || langs.empty() || langs.contains("go")) return false;
  const auto sum = counted(*langs.begin(), r.output);
  return sum && sum->total == 0;
}

bool all_beside(const project::Schema& schema, const std::vector<analysis::CodeFile>& files, const std::vector<std::string>& blocks) {
  bool any = false;
  for (const auto& b : schema.blocks) {
    if (!b.has_code() || std::ranges::none_of(blocks, [&](const std::string& a) { return project::Schema::is_under(a, b.id); })) continue;
    // A test in C++ or a starter file is enough: CMake has a target for it.
    if (has_cpp_files(files, b.id) || (!analysis::without_headers(files, b.id) && !project::flat_block(schema.project, b))) return false;
    any = true;
  }
  return any;
}

void join_tests(std::vector<BlockTests>& into, const std::vector<BlockTests>& more) {
  const auto add = [](Counts& a, const Counts& b) {
    a.pass += b.pass;
    a.total += b.total;
  };
  for (const auto& b : more) {
    const auto have = std::ranges::find(into, b.block, &BlockTests::block);
    if (have == into.end()) {
      into.push_back(b);
      continue;
    }
    add(have->contract, b.contract);
    add(have->unit, b.unit);
    add(have->integration, b.integration);
    have->build_failed = have->build_failed || b.build_failed;
    have->failures.insert(have->failures.end(), b.failures.begin(), b.failures.end());
  }
}

Result<BesideTests> tests_beside(const project::Schema& schema, const project::Config& cfg, const std::vector<analysis::CodeFile>& files,
                                 const std::vector<std::string>& asked, const Patience& patience) {
  BesideTests out;
  // ctest runs what CMake built, whatever calls it.
  const auto said = only_ctest(schema.root, cfg.test_command) ? std::string() : cfg.test_command;
  std::map<std::pair<std::string, std::string>, std::vector<std::string>> tests;  // block and language -> its files of tests
  for (const auto& b : schema.blocks) {
    // Beside C++ a file of Python is as well something its tests read, if the card does not say that the block is in Python.
    if (!analysis::without_headers(files, b.id) && !project::flat_block(schema.project, b)) continue;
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
  std::set<std::string> unknown, skipped, left;  // left: for the project's own command, which runs them all at once
  const auto go_on = [&](const std::string& command, const std::string& block, const std::string& lang) -> Result<void> {
    bool plain_python = base::contains(command, "python_tests.py");
    auto o = patient(base::shell_argv(command), schema.root, patience);
    modules_from_root(schema.root, command, o.env);
    o.max_output = std::size_t{64} << 20;  // the sum is the last it writes, behind all that the tests wrote
    auto r = base::run(o);
    if (!r) return std::unexpected(r.error());
    if (no_pytest(command, *r)) {
      if (const auto plain = without_pytest(schema.root, command); !plain.empty()) {
        plain_python = true;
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
    auto sum = counted(lang, r->output);
    if (r->ok() && sum && sum->total == 0) {
      skipped.insert(block);
      return {};
    }
    const bool ended = plain_python && ended_early(*r);
    const bool ok = r->ok() && !ended;
    if (!sum || sum->total == 0) sum = Counts{ok ? 1 : 0, 1};
    if (ok) sum->pass = sum->total;
    else sum->pass = std::min(sum->pass, sum->total - 1);
    auto& t = found[block];
    t.unit.pass += sum->pass;
    t.unit.total += sum->total;
    if (ok) return {};
    const auto mine = std::ranges::find(failed, block, &BlockTests::block);
    if (ended) t.failures.push_back(fmt::format("unit: {} ended before its tests were done: one of them ends the program", command));
    else if (mine != failed.end()) t.failures.insert(t.failures.end(), mine->failures.begin(), mine->failures.end());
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
    if (auto r = go_on(command, block, lang); !r) return std::unexpected(r.error());
    if (!out.cut.empty()) break;
  }
  if (!left.empty() && out.cut.empty()) {
    if (auto r = go_on(said, "", ""); !r) return std::unexpected(r.error());
  }
  for (auto& [id, t] : found) {
    t.block = id;
    out.blocks.push_back(std::move(t));
  }
  out.unknown.assign(unknown.begin(), unknown.end());
  std::ranges::copy_if(skipped, std::back_inserter(out.skipped), [&](const std::string& id) { return !found.contains(id); });
  return out;
}

}  // namespace kk::build
