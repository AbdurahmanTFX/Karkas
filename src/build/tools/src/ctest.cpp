#include "kk/build/runner.hpp"

#include "log_lines.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fmt/format.h>
#include <map>
#include <regex>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"

namespace kk::build {

namespace {

// What `ctest -V` says of each test, by its number: "Start N: name", then every line of test N behind "N: ", then its result.
struct CtestLog {
  std::map<int, std::string> names;
  std::map<int, std::vector<std::string>> lines;
  std::map<int, bool> passed;
  std::size_t begun = 0;
};

CtestLog read_ctest(std::string_view out) {
  CtestLog log;
  static const std::regex start_re(R"(^\s*Start\s+(\d+):\s+(\S+))");
  static const std::regex result_re(R"(Test\s+#(\d+):\s+(\S+)\s+\.*\s*(\*{0,3})(Passed|Failed|Not Run|Timeout|Exception|\S+))");
  for (const auto& l : base::split(out, '\n', false)) {
    // What the tests print first, without a regular expression: a check that fails in a loop fills megabytes.
    const auto digits = std::min(l.find_first_not_of("0123456789"), l.size());
    if (digits > 0 && digits < 9 && l.compare(digits, 2, ": ") == 0) {
      log.lines[std::stoi(l.substr(0, digits))].push_back(l.substr(digits + 2));
      continue;
    }
    std::smatch m;
    if (std::regex_search(l, m, start_re)) {
      log.names[std::stoi(m[1])] = m[2];
      ++log.begun;
    } else if (std::regex_search(l, m, result_re)) {
      int n = std::stoi(m[1]);
      log.names.emplace(n, m[2]);
      log.passed[n] = m[4] == "Passed";
    }
  }
  return log;
}

}  // namespace

std::vector<BlockTests> parse_ctest_output(std::string_view out, const fs::path& root, const std::map<int, std::string>& ended) {
  static const std::regex summary_re(R"(\[doctest\] test cases:\s*(\d+)\s*\|\s*(\d+) passed\s*\|\s*(\d+) failed)");
  auto [names, lines, passed, begun] = read_ctest(out);
  std::map<std::string, BlockTests> blocks;
  for (const auto& [n, name] : names) {
    const auto end = ended.find(n);
    if (end != ended.end() && end->second.empty()) continue;
    auto slash = name.rfind('/');
    std::string block = slash == std::string::npos ? name : name.substr(0, slash);
    std::string kind = slash == std::string::npos ? "unit" : name.substr(slash + 1);
    if (auto colon = kind.find(':'); colon != std::string::npos) kind.resize(colon);  // "unit:<program>", a standalone test
    auto& bt = blocks[block];
    bt.block = block;
    Counts* c = kind == "contract" ? &bt.contract : kind == "integration" ? &bt.integration : &bt.unit;
    bool found = false;
    std::string current_case;
    std::string pending_loc;
    for (const auto& l : lines[n]) {
      std::smatch m;
      if (l.starts_with("[doctest]") && std::regex_search(l, m, summary_re)) {
        int total = std::stoi(m[1]);
        int pass = std::stoi(m[2]);
        c->total += total;
        c->pass += pass;
        found = true;
      } else if (l.starts_with("TEST CASE:")) {
        current_case = std::string(base::trim(std::string_view(l).substr(10)));
      } else if (base::contains(l, ": ERROR: ") || base::contains(l, ": FATAL ERROR: ")) {
        auto loc = l.substr(0, std::min(l.find(": ERROR: "), l.find(": FATAL ERROR: ")));
        loc = without_root(std::move(loc), root);
        std::string entry = fmt::format("{}: {} ({})", kind, current_case.empty() ? "?" : current_case, loc);
        if (std::find(bt.failures.begin(), bt.failures.end(), entry) == bt.failures.end()) bt.failures.push_back(entry);
      }
    }
    bool ok = passed.contains(n) && passed[n];
    if (!found || end != ended.end()) {
      // Crash, missing executable, a non-doctest test or one that hangs, also behind its summary: count it as one case.
      c->total += 1;
      c->pass += ok ? 1 : 0;
      bool missing = false;
      for (const auto& l : lines[n]) missing = missing || base::contains(l, "Could not find executable");
      if (missing) bt.build_failed = true;
      if (!ok) {
        bt.failures.push_back(end != ended.end() ? fmt::format("{}: {} (hangs: {})", kind, name, end->second)
                                                 : fmt::format("{}: {} (no doctest summary: crash or missing executable)", kind, name));
      }
    }
  }
  std::vector<BlockTests> v;
  for (auto& [_, b] : blocks) v.push_back(std::move(b));
  return v;
}

std::string summarize(const std::vector<BlockTests>& blocks) {
  std::string out;
  for (const auto& b : blocks) {
    std::string line = "tests " + b.block;
    if (b.contract.total > 0) line += fmt::format(" contract {}/{}", b.contract.pass, b.contract.total);
    if (b.unit.total > 0) line += fmt::format(" unit {}/{}", b.unit.pass, b.unit.total);
    if (b.integration.total > 0) line += fmt::format(" integration {}/{}", b.integration.pass, b.integration.total);
    if (b.build_failed) line += " build=failed";
    out += line + "\n";
    std::size_t shown = 0;
    for (const auto& f : b.failures) {
      if (++shown > 10) {
        out += fmt::format("fail ... {} more\n", b.failures.size() - 10);
        break;
      }
      out += "fail " + f + "\n";
    }
  }
  return out.empty() ? "tests none\n" : out;
}

Result<TestSummary> test(const TestOptions& opts) {
  TestSummary s;
  auto bdir = opts.build_dir.empty() ? opts.source / "build" : opts.build_dir;
  std::vector<std::string> argv = {"ctest", "--test-dir", bdir.string(), "-V", "--timeout", kNoCtestTimeout};
  if (!opts.blocks.empty()) {
    std::vector<std::string> alts;
    for (const auto& b : opts.blocks) alts.push_back(base::replace_all(b, ".", "\\."));
    argv.push_back("-L");
    argv.push_back("^(" + base::join(alts, "|") + ")$");
  }
  std::map<std::string, std::string> env;
  if (!opts.probe_dir.empty()) {
    std::error_code ec;
    fs::create_directories(opts.probe_dir, ec);
    env["KARKAS_PROBE_DIR"] = opts.probe_dir.string();
    if (!opts.probe_run.empty()) env["KARKAS_PROBE_RUN"] = opts.probe_run;
  }
  bool fine = true;
  std::map<int, std::string> ended;
  // A test that hangs is ended with the ctest that runs it; another ctest goes on with those behind it (it counts the tests of these labels).
  for (std::size_t begun = 0;;) {
    auto now = argv;
    if (begun > 0) now.insert(now.end(), {"-I", fmt::format("{},{}", begun + 1, begun + 10'000)});
    auto o = patient(std::move(now), opts.source, opts.patience);
    o.env = env;
    const auto r = base::run(o);
    if (!r) return std::unexpected(r.error());
    s.log += r->output;
    fine = fine && r->ok();
    if (r->cut.empty()) break;
    const auto log = read_ctest(r->output);
    for (const auto& [n, name] : log.names) {
      if (!log.passed.contains(n)) ended[n] = r->hung ? r->cut : "";
    }
    if (!r->hung || log.begun == 0) {
      s.cut = r->cut;
      break;
    }
    begun += log.begun;
  }
  s.blocks = parse_ctest_output(s.log, opts.source, ended);
  s.ok = fine && std::all_of(s.blocks.begin(), s.blocks.end(), [](const BlockTests& b) {
    return !b.build_failed && b.contract.pass == b.contract.total && b.unit.pass == b.unit.total &&
           b.integration.pass == b.integration.total;
  });
  s.text = s.blocks.empty() && base::contains(s.log, "No tests were found") ? "tests none found\n" : summarize(s.blocks);
  if (!s.cut.empty()) s.text += fmt::format("the tests are not finished: {}\n", s.cut);
  return s;
}

}  // namespace kk::build
