#include <algorithm>
#include <array>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

#include "definitions.hpp"
#include "kk/base/text.hpp"

namespace kk::analysis {

namespace {

bool env_name(std::string_view s) {
  return s.size() >= 2 && s.size() <= 80 && s[0] >= 'A' && s[0] <= 'Z' &&
         std::ranges::all_of(s, [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; });
}

// The code right before a string reads or writes the environment: getenv("X"), os.environ["X"], env::var("X").
bool env_before(std::string_view before) {
  while (!before.empty() && (before.back() == ' ' || before.back() == '(' || before.back() == '[' || before.back() == '!')) before.remove_suffix(1);
  static constexpr std::array<std::string_view, 12> kReaders = {"getenv", "Getenv", "GetEnv", "LookupEnv", "environ", "environ.get", "env::var", "env::var_os", "env", "ENV", "ENV.fetch", "GetEnvironmentVariable"};
  for (auto r : kReaders) {
    if (!before.ends_with(r)) continue;
    const auto rest = before.substr(0, before.size() - r.size());
    if (r != "env" && r != "ENV") return true;
    if (rest.empty() || (std::isalnum(static_cast<unsigned char>(rest.back())) == 0 && rest.back() != '_')) return true;
  }
  return before.ends_with("setenv") || before.ends_with("putenv");
}

// A file with data that a program names in its code, "conf/app.toml"; not ".toml", a pattern or an address.
bool data_file(std::string_view s) {
  static constexpr std::array<std::string_view, 19> kData = {".json", ".jsonl", ".toml", ".yaml", ".yml", ".ini", ".cfg", ".conf", ".db", ".sqlite", ".csv", ".tsv", ".log", ".lock", ".xml", ".ksl", ".bin", ".dat", ".txt"};
  if (s.size() < 5 || s.size() > 100) return false;
  if (s.find_first_of(" \t\n*?{}<>|%$\\:") != std::string_view::npos) return false;
  const auto dot = s.rfind('.');
  if (dot == std::string_view::npos || dot == 0 || s[dot - 1] == '/') return false;
  return std::ranges::find(kData, s.substr(dot)) != kData.end();
}

}  // namespace

std::vector<std::string> shared_flows(std::string_view code) {
  std::vector<std::string> out;
  for (std::size_t i = 0; i < code.size(); ++i) {
    const char q = code[i];
    if (q == '"' || q == '\'' || q == '`') {
      std::size_t j = i + 1;
      while (j < code.size() && code[j] != q && code[j] != '\n') j += code[j] == '\\' ? 2 : 1;
      if (j >= code.size() || code[j] != q) continue;  // no string: a lifetime, a digit separator
      const auto s = code.substr(i + 1, j - i - 1);
      if (env_name(s) && env_before(code.substr(0, i))) out.push_back("env:" + std::string(s));
      else if (data_file(s)) out.push_back("file:" + std::string(s));
      i = j;
      continue;
    }
    constexpr std::string_view kNode = "process.env.";
    if (q == 'p' && code.substr(i).starts_with(kNode)) {
      auto j = i + kNode.size();
      while (j < code.size() && (std::isalnum(static_cast<unsigned char>(code[j])) != 0 || code[j] == '_')) ++j;
      if (const auto s = code.substr(i + kNode.size(), j - i - kNode.size()); env_name(s)) out.push_back("env:" + std::string(s));
      i = j - 1;
    }
  }
  std::ranges::sort(out);
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

}  // namespace kk::analysis
