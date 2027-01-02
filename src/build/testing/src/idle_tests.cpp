// Tests that say nothing (docs/adr/0123): those no build compiles, those that ask nothing.
#include <algorithm>
#include <filesystem>
#include <regex>
#include <string>
#include <string_view>
#include <vector>

#include "idle_tests.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/lang.hpp"

namespace kk::build {

namespace {

// Without comments and what stands between double quotes. A line that begins with "#" is a comment or the preprocessor.
std::string code_alone(std::string_view text) {
  std::string out;
  bool line_start = true;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    const auto skip_to = [&](std::string_view end, bool with_end) {
      const auto at = text.find(end, i + 2 > text.size() ? text.size() : i + (end == "\n" ? 0 : 2));
      i = at == std::string_view::npos ? text.size() : at + (with_end ? end.size() : 0) - 1;
    };
    if (text.substr(i, 2) == "//" || (line_start && c == '#' && text.substr(i, 2) != "#[")) skip_to("\n", false);
    else if (text.substr(i, 2) == "/*") skip_to("*/", true);
    else if (c == '"') {
      for (++i; i < text.size() && text[i] != '"' && text[i] != '\n'; ++i) i += text[i] == '\\' ? 1 : 0;
      out += "\"\"";
    } else {
      out += c;
      line_start = c == '\n' || (line_start && (c == ' ' || c == '\t'));
    }
  }
  return out;
}

}  // namespace

bool checks_something(std::string_view test_file) {
  // A call of what asks, with or without its parentheses (Ruby), the short words of the runners of JavaScript, and an end by hand.
  static const std::regex asks(R"((check|require|expect|assert|refute|should|verify|equal|matches|fatal|fail|abort|exit|error)\w*[!?]?\s*\()"
                               R"(|\b(assert|refute|expect)\w*[!?]?\s+[^\s=:;]|\.should(_not)?\b|\bshould_panic\b|\b(ok|is|isnt)\s*\()"
                               R"(|\bt\.(is|ok|not\w*|true|false|truthy|falsy|equals?|same|deep\w*|throws\w*|like|regex|snapshot|pass)\b)"
                               R"(|\b(throw|raise|panic)\b|\breturn\s+(?!0\s*;)[^;\s])",
                               std::regex::icase | std::regex::optimize);
  return std::regex_search(code_alone(test_file), asks);
}

std::vector<std::string> left_out(const fs::path& root, const project::Config& cfg, const Compiled& compiled, const std::vector<analysis::CodeFile>& files) {
  std::vector<std::string> out;
  if (!compiled.all) return out;
  const auto runs = cfg.test_command.empty() ? CompilerCalls{} : compiler_calls(std::regex_replace(cfg.test_command, std::regex(R"((^|&&|;)\s*ctest\b)"), "$1 true"), root);
  if (!runs.whole) return out;
  for (const auto& f : files) {
    const auto* lang = f.role == "test" ? project::language_of(f.path) : nullptr;
    if (lang == nullptr || lang->id != "cpp" || project::is_interface_file(f.path)) continue;
    const auto file = base::normalize(root / f.path);
    if (!compiled.commands.contains(file) && !compiled.objects.contains(f.path) && !runs.commands.contains(file)) out.push_back(f.path);
  }
  std::ranges::sort(out);
  return out;
}

}  // namespace kk::build
