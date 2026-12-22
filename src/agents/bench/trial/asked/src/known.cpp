#include "kk/agents/trial_asked.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <map>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/agents/trial_plan.hpp"
#include "kk/analysis/units.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"

namespace kk::agents {

namespace {

constexpr int kNames = 20;           // asked for of one file
constexpr std::size_t kLetters = 5;  // a shorter name is a word anybody says
constexpr std::size_t kFewest = 3;   // names a file must have to be asked about

std::set<std::string> names_in(std::string_view text) {
  std::set<std::string> out;
  std::string name;
  for (const char c : std::string(text) + " ") {
    if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_') name.push_back(c);
    else if (!name.empty()) out.insert(std::exchange(name, {}));
  }
  return out;
}

// "Ring::pop" -> "pop"
std::string last_of(std::string_view name) {
  const auto at = name.rfind(':');
  return std::string(at == std::string_view::npos ? name : name.substr(at + 1));
}

}  // namespace

double Familiar::share() const {
  int names = 0, right = 0;
  for (const auto& f : files) {
    names += f.names;
    right += f.right;
  }
  return names == 0 ? 0 : static_cast<double>(right) / names;
}

Result<Familiar> knows_code(const analysis::UnitGraph& code, const std::string& repository, int files, std::uint64_t seed, const AskModel& ask) {
  std::map<std::string, std::set<std::string>> of_file;
  for (const auto& u : code.units) {
    if (u.kind != "function" && u.kind != "type") continue;
    const auto name = last_of(u.plain());
    if (name.size() < kLetters || u.at.empty()) continue;
    if (!names_in(u.at.front().path).contains(name)) of_file[u.at.front().path].insert(name);
  }
  std::vector<std::string> paths;
  for (const auto& [path, names] : of_file) {
    if (names.size() >= kFewest) paths.push_back(path);
  }
  std::mt19937_64 rng(seed);
  for (std::size_t i = paths.size(); i > 1; --i) std::swap(paths[i - 1], paths[rng() % i]);
  if (paths.size() > static_cast<std::size_t>(std::max(files, 0))) paths.resize(static_cast<std::size_t>(std::max(files, 0)));
  Familiar out;
  for (const auto& path : paths) {
    const auto& real = of_file.at(path);
    const auto said = ask(fmt::format("From memory, without looking anything up: which functions and types does the file {} of the repository {} define? Up to {} names, one per line, nothing else. "
                                      "Write \"unknown\" when you do not know.",
                                      path, repository, kNames));
    if (!said) return std::unexpected(said.error());
    out.usd += said->usd;
    const auto names = names_in(said->text);
    const auto right = std::ranges::count_if(real, [&](const auto& n) { return names.contains(n); });
    const auto asked = std::min<int>(kNames, static_cast<int>(real.size()));
    out.files.push_back({path, asked, std::min<int>(asked, static_cast<int>(right))});
  }
  return out;
}

Result<bool> knows_task(const TrialTask& t, const std::string& repository, const AskModel& ask) {
  const auto told = names_in(t.text);
  std::set<std::string> secret;
  for (const auto& f : t.functions) {
    if (const auto name = last_of(f); name.size() >= kLetters && !told.contains(name)) secret.insert(name);
  }
  if (secret.empty()) return false;
  const auto said = ask(fmt::format("From memory, without looking anything up: how was this solved in the repository {}?\n\n{}\n\nName the functions that were changed, one per line, nothing else. "
                                    "Write \"unknown\" when you do not know.",
                                    repository, t.text));
  if (!said) return std::unexpected(said.error());
  const auto names = names_in(said->text);
  return std::ranges::any_of(secret, [&](const auto& n) { return names.contains(n); });
}

}  // namespace kk::agents
