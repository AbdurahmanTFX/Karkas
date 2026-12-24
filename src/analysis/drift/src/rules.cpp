#include "rules.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis::rules {

void add(CheckOutput& out, std::string code, char severity, std::string block, std::string message, std::string file, int line) {
  out.issues.push_back(project::Issue{std::move(code), severity, std::move(block), std::move(message), {std::move(file), line, 0}});
}

// Every identifier of a source text, without those of // and /* */ comments.
std::vector<std::string> identifiers_outside_comments(std::string_view text) {
  std::vector<std::string> out;
  std::string cur;
  for (std::size_t i = 0; i <= text.size(); ++i) {
    const char c = i < text.size() ? text[i] : ' ';
    if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') {
      cur.push_back(c);
      continue;
    }
    if (!cur.empty()) out.push_back(std::move(cur));
    cur.clear();
    if (c != '/' || i + 1 >= text.size()) continue;
    if (text[i + 1] == '/') i = std::min(text.find('\n', i), text.size());
    if (text.compare(i, 2, "/*") == 0) i = std::min(text.find("*/", i + 2), text.size() - 1) + 1;
  }
  return out;
}

}  // namespace kk::analysis::rules
