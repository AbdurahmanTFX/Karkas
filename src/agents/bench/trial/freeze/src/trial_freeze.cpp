#include "kk/agents/trial_freeze.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <iterator>
#include <map>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/seal.hpp"
#include "kk/base/text.hpp"

namespace kk::agents {

namespace fs = std::filesystem;

namespace {

using Sums = std::map<std::string, std::string>;  // path from the folder of the trial -> sum

const std::map<std::string, std::vector<std::string>> kFiles = {
    {"prereg", {"trial.json", "PREREG.md", "prompts"}},
    {"cards", {"cards"}},
    {"selection", {"tasks.json", "selection.md", "checks"}},
    {"formulas", {"formulas.json"}},
};

fs::path sums_file(const fs::path& dir, const std::string& stage) { return dir / (stage + ".sha256"); }

Result<Sums> sums_now(const fs::path& dir, const std::string& stage) {
  Sums out;
  auto add = [&](const fs::path& file) -> VoidResult {
    auto text = base::read_file(file);
    if (!text) return std::unexpected(text.error());
    out[fs::relative(file, dir).generic_string()] = base::sha256_hex(*text);
    return {};
  };
  for (const auto& name : kFiles.at(stage)) {
    const auto at = dir / name;
    std::error_code ec;
    if (fs::is_regular_file(at, ec)) {
      if (auto r = add(at); !r) return std::unexpected(r.error());
    } else if (fs::is_directory(at, ec)) {
      for (fs::recursive_directory_iterator it(at, ec), end; it != end; it.increment(ec)) {
        std::error_code kind;
        if (!it->is_regular_file(kind)) continue;
        if (auto r = add(it->path()); !r) return std::unexpected(r.error());
      }
      if (ec) return fail("trial", fmt::format("cannot read {}: {}", at.string(), ec.message()));  // a sum over a part of it says nothing
    }
  }
  return out;
}

Sums sums_then(const fs::path& dir, const std::string& stage) {
  Sums out;
  for (const auto& l : base::split(base::read_file(sums_file(dir, stage)).value_or(""), '\n')) {
    if (l.size() > 66) out[l.substr(66)] = l.substr(0, 64);
  }
  return out;
}

VoidResult write_sums(const fs::path& dir, const std::string& stage, const Sums& sums) {
  std::string text;
  for (const auto& [path, sum] : sums) text += sum + "  " + path + "\n";
  return base::write_file(sums_file(dir, stage), text);
}

VoidResult known(const std::string& stage) {
  if (kFiles.contains(stage)) return {};
  return fail("trial", fmt::format("'{}' is no stage of a trial: {}", stage, base::join(trial_stages(), ", ")));
}

std::vector<std::string> changed_in(const fs::path& dir, const std::string& stage) {
  std::vector<std::string> out;
  if (!is_frozen(dir, stage)) return out;
  const auto then = sums_then(dir, stage);
  const auto now = sums_now(dir, stage);
  if (!now) return {now.error().message};
  for (const auto& [path, sum] : then) {
    const auto it = now->find(path);
    if (it == now->end()) out.push_back(path + ": gone");
    else if (it->second != sum) out.push_back(path + ": changed");
  }
  for (const auto& [path, _] : *now) {
    if (!then.contains(path)) out.push_back(path + ": new");
  }
  return out;
}

std::string today() {
  const auto tm = base::utc_tm(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
  char buf[16];
  return {buf, std::strftime(buf, sizeof buf, "%Y-%m-%d", &tm)};
}

}  // namespace

const std::vector<std::string>& trial_stages() {
  static const std::vector<std::string> all = {"prereg", "cards", "selection", "formulas"};
  return all;
}

bool is_frozen(const fs::path& dir, const std::string& stage) {
  std::error_code ec;
  return fs::exists(sums_file(dir, stage), ec);
}

VoidResult freeze(const fs::path& dir, const std::string& stage) {
  if (auto r = known(stage); !r) return r;
  if (is_frozen(dir, stage)) return fail("trial", fmt::format("{} is closed already: a change after that needs its reason (karkas trial deviate {} \"why\")", stage, stage));
  for (const auto& s : trial_stages()) {
    if (s == stage) break;
    if (auto r = expect_frozen(dir, s); !r) return r;
  }
  const auto sums = sums_now(dir, stage);
  if (!sums) return std::unexpected(sums.error());
  for (const auto& name : kFiles.at(stage)) {
    if (name == "checks" || name == "prompts") continue;  // there may be none
    const bool there = std::ranges::any_of(*sums, [&](const auto& x) { return x.first == name || x.first.starts_with(name + "/"); });
    if (!there) return fail("trial", fmt::format("nothing to close: {} is missing", (dir / name).string()));
  }
  return write_sums(dir, stage, *sums);
}

std::vector<std::string> changed_since(const fs::path& dir) {
  std::vector<std::string> out;
  for (const auto& s : trial_stages()) std::ranges::move(changed_in(dir, s), std::back_inserter(out));
  return out;
}

VoidResult expect_frozen(const fs::path& dir, const std::string& stage) {
  if (auto r = known(stage); !r) return r;
  for (const auto& s : trial_stages()) {
    if (!is_frozen(dir, s)) return fail("trial", fmt::format("{} is not closed yet: karkas trial freeze {}", s, s));
    if (const auto changed = changed_in(dir, s); !changed.empty()) {
      return fail("trial", fmt::format("changed after it was announced: {}. Put it back, or say why: karkas trial deviate {} \"why\"", base::join(changed, ", "), s));
    }
    if (s == stage) break;
  }
  return {};
}

VoidResult deviate(const fs::path& dir, const std::string& stage, const std::string& why) {
  if (auto r = known(stage); !r) return r;
  if (!is_frozen(dir, stage)) return fail("trial", stage + " is not closed yet: change what you like");
  const auto reason = base::join(base::split_ws(why), " ");
  if (reason.empty()) return fail("trial", "a deviation needs its reason");
  const auto changed = changed_in(dir, stage);
  if (changed.empty()) return fail("trial", "nothing of " + stage + " changed");
  const auto file = dir / "DEVIATIONS.md";
  auto text = base::read_file(file).value_or("# Deviations\n\nWhat was changed after it was announced, and why.\n\n");
  text += fmt::format("- {} {}: {}. {}\n", today(), stage, base::join(changed, ", "), reason);
  if (auto r = base::write_file(file, text); !r) return r;
  const auto sums = sums_now(dir, stage);
  if (!sums) return std::unexpected(sums.error());
  return write_sums(dir, stage, *sums);
}

std::vector<std::string> deviations(const fs::path& dir) {
  std::vector<std::string> out;
  for (const auto& l : base::split(base::read_file(dir / "DEVIATIONS.md").value_or(""), '\n')) {
    if (l.starts_with("- ")) out.push_back(l.substr(2));
  }
  return out;
}

}  // namespace kk::agents
