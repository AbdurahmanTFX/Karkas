#include "own.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <regex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "commands.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/build/runner.hpp"
#include "kk/project/config.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

// `cmake --build build && ctest -j4`: a call of ctest is its end, which takes more words.
bool ends_in_ctest(const std::string& command) {
  const auto at = command.rfind("&&");
  const auto words = words_of(at == std::string::npos ? command : command.substr(at + 2));
  if (!words) return false;
  const auto first = std::ranges::find_if(*words, [](const Word& w) { return !base::contains(w.text, "="); });  // NAME=value goes before it
  return first != words->end() && program_of(first->text) == "ctest";
}

// The name of a file says that it holds tests, as pytest and node look for them: test_ring.py, ring.test.js, ring.spec.ts, ring_test.go.
bool names_test(const std::string& path) {
  const auto name = base::to_lower(fs::path(path).filename().string());
  const auto stem = fs::path(name).stem().string();
  if (name.ends_with(".py")) return stem.starts_with("test_") || stem.ends_with("_test");
  return base::contains(name, ".test.") || base::contains(name, ".spec.") || stem == "test" || stem.starts_with("test-") || stem.starts_with("test_") ||
         stem.ends_with("-test") || stem.ends_with("_test");
}

}  // namespace

OwnTests::OwnTests(const project::Schema& schema, const project::Config& cfg, const std::vector<analysis::CodeFile>& files, Patience patience)
    : schema_(schema), cfg_(cfg), files_(files), patience_(std::move(patience)), ctest_(cfg.test_command.empty() || ends_in_ctest(cfg.test_command)) {
  if (cfg.test_command.empty()) {
    all_ = {{"ctest", "--test-dir", (schema.root / cfg.build_dir).string(), "--output-on-failure", "--timeout", kNoCtestTimeout}, "ctest"};
  } else {
    all_ = {base::shell_argv(cfg.test_command), cfg.test_command};
  }
}

OwnTests::Call OwnTests::with(const std::vector<std::string>& more) const {
  Call c = all_;
  for (const auto& w : more) c.shown += " " + quoted(w);
  if (cfg_.test_command.empty()) c.argv.insert(c.argv.end(), more.begin(), more.end());
  else c.argv = base::shell_argv(c.shown);
  return c;
}

const std::map<std::string, std::vector<std::string>>& OwnTests::labelled() {
  if (labelled_) return *labelled_;
  auto& out = labelled_.emplace();
  if (!ctest_) return out;
  auto o = patient(with({"--show-only=json-v1"}).argv, schema_.root, patience_);
  o.max_output = std::size_t{64} << 20;
  const auto r = base::run(o);
  if (!r || !r->ok()) return out;
  // The command may print something before it comes to ctest.
  const auto line = r->output.starts_with("{") ? 0 : r->output.find("\n{");
  const auto end = r->output.rfind('}');
  if (line == std::string::npos || end == std::string::npos || end < line) return out;
  const auto j = json::parse(std::string_view(r->output).substr(line, end - line + 1), nullptr, false);
  if (!j.is_object() || !j.contains("tests") || !j["tests"].is_array()) return out;
  for (const auto& t : j["tests"]) {
    if (!t.is_object() || !t.contains("name") || !t["name"].is_string()) continue;
    auto& blocks = out[t["name"].get<std::string>()];
    if (!t.contains("properties") || !t["properties"].is_array()) continue;
    for (const auto& p : t["properties"]) {
      if (!p.is_object() || !p.contains("name") || p["name"] != "LABELS" || !p.contains("value") || !p["value"].is_array()) continue;
      for (const auto& l : p["value"]) {
        if (l.is_string() && schema_.find(l.get<std::string>()) != nullptr) blocks.push_back(l.get<std::string>());
      }
    }
  }
  return out;
}

std::vector<std::string> OwnTests::tests_of(const project::Block& b, bool by_name) const {
  std::vector<std::string> out;
  for (const auto& f : files_) {
    // Beside the code, and among the files of an imported card, only the name of a file says that it holds tests.
    if (f.block == b.id && (names_test(f.path) || (f.role == "test" && !by_name))) out.push_back(f.path);
  }
  return out;
}

std::string OwnTests::folder_of(const project::Block& b) const {
  if (!b.has_code()) return "tests/integration/" + b.id;
  if (!b.external()) return b.dir;
  std::optional<fs::path> common;
  for (const auto& f : b.file_list()) {
    const auto dir = fs::path(f).parent_path();
    if (!common) {
      common = dir;
      continue;
    }
    const auto [here, there] = std::ranges::mismatch(*common, dir);
    fs::path both;
    for (auto i = common->begin(); i != here; ++i) both /= *i;
    common = both;
  }
  return !common || common->empty() ? "." : common->generic_string();
}

std::vector<OwnTests::Call> OwnTests::by_block_command(const std::vector<std::string>& blocks) const {
  std::vector<Call> out;
  for (const auto& id : blocks) {
    const auto* b = schema_.find(id);
    if (b == nullptr) continue;
    auto files = tests_of(*b, true);
    if (files.empty()) files = tests_of(*b, false);
    if (files.empty() && (!b->has_code() || base::contains(cfg_.test_block_command, "{files}"))) continue;
    std::string named;
    for (const auto& f : files) named += (named.empty() ? "" : " ") + quoted(f);
    auto command = base::replace_all(cfg_.test_block_command, "{block}", id);
    command = base::replace_all(command, "{dir}", quoted(folder_of(*b)));
    command = base::replace_all(command, "{files}", named);
    out.push_back({base::shell_argv(command), command});
  }
  return out;
}

std::optional<std::vector<OwnTests::Call>> OwnTests::by_labels(const std::vector<std::string>& blocks) {
  const auto& tests = labelled();
  if (std::ranges::all_of(tests, [](const auto& t) { return t.second.empty(); })) return std::nullopt;
  std::vector<std::string> mine;
  for (const auto& id : blocks) {
    if (std::ranges::any_of(tests, [&](const auto& t) { return std::ranges::contains(t.second, id); })) mine.push_back(base::replace_all(id, ".", "\\."));
  }
  if (mine.empty()) return std::vector<Call>{};
  return std::vector{with({"-L", "^(" + base::join(mine, "|") + ")$"})};
}

std::optional<std::vector<OwnTests::Call>> OwnTests::by_files(const std::vector<std::string>& blocks, const std::vector<std::string>& also) const {
  std::vector<std::string> files;
  for (const auto& id : blocks) {
    const auto* b = schema_.find(id);
    if (b == nullptr) continue;
    const auto mine = tests_of(*b, true);
    if (mine.empty() && !tests_of(*b, false).empty()) return std::nullopt;  // tests with names of their own
    files.insert(files.end(), mine.begin(), mine.end());
  }
  const bool none = files.empty();
  if (none && std::ranges::none_of(schema_.blocks, [&](const project::Block& b) { return !tests_of(b, true).empty(); })) return std::nullopt;
  for (const auto& f : also) {
    if (!std::ranges::contains(files, f)) files.push_back(f);
  }
  const auto command = tests_in(schema_.root, cfg_.test_command, files);
  if (command.empty()) return std::nullopt;
  if (files.empty()) return std::vector<Call>{};
  return std::vector<Call>{{base::shell_argv(command), command}};
}

std::optional<std::vector<OwnTests::Call>> OwnTests::alone(const std::vector<std::string>& blocks, const std::vector<std::string>& also) {
  std::optional<std::vector<Call>> out;
  if (!cfg_.test_block_command.empty()) out = by_block_command(blocks);
  else if (!ctest_) out = by_files(blocks, also);
  else if (also.empty()) out = by_labels(blocks);  // a test of this ticket has no label yet
  if (!out || !out->empty()) return out;
  // Imported blocks keep their tests anywhere: that none is known does not mean that there is none.
  const bool imported = std::ranges::any_of(blocks, [&](const std::string& id) {
    const auto* b = schema_.find(id);
    return b != nullptr && b->external();
  });
  return imported ? std::nullopt : out;
}

std::vector<BlockTests> OwnTests::failed(const std::string& output) {
  // "  12 - player/player: plays (Failed)       player slow"; the labels stand there since CMake 4
  static const std::regex row(R"(^\d+ - (.*) \([^()]*\)(\s+(.*))?$)");
  std::map<std::string, BlockTests> found;
  bool list = false;
  for (const auto& raw : base::split(output, '\n')) {
    const auto l = std::string(base::trim(raw));
    if (l == "The following tests FAILED:") {
      list = true;
      continue;
    }
    std::smatch m;
    if (!list || !std::regex_match(l, m, row)) {
      list = false;
      continue;
    }
    const auto name = m[1].str();
    auto blocks = base::split_ws(m[3].str());
    std::erase_if(blocks, [&](const std::string& b) { return schema_.find(b) == nullptr; });
    if (blocks.empty()) {
      const auto& tests = labelled();
      if (const auto it = tests.find(name); it != tests.end()) blocks = it->second;
    }
    if (blocks.empty()) blocks.emplace_back();
    for (const auto& b : blocks) {
      auto& t = found[b];
      t.block = b;
      t.failures.push_back("unit: " + (!b.empty() && name.starts_with(b + "/") ? name.substr(b.size() + 1) : name));
    }
  }
  std::vector<BlockTests> out;
  for (auto& [_, t] : found) out.push_back(std::move(t));
  return out;
}

}  // namespace kk::build
