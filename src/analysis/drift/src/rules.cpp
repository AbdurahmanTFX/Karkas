#include "rules.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis::rules {

void add(CheckOutput& out, std::string code, char severity, std::string block, std::string message, std::string file, int line) {
  out.issues.push_back(project::Issue{std::move(code), severity, std::move(block), std::move(message), {std::move(file), line, 0}});
}

std::vector<std::string> identifiers_outside_comments(std::string_view text, const std::string& file) {
  const auto* lang = project::language_of(file);
  if (lang == nullptr) lang = project::language_by_id("cpp");
  std::vector<std::string> out;
  std::string cur;
  char quote = 0;  // of the string it is in: no comment begins there
  const auto past = [&](std::string_view end, std::size_t from) {  // the last character before the text goes on
    const auto at = text.find(end, from);
    return at == std::string_view::npos ? text.size() : at + end.size() - 1;
  };
  // Where a comment, or a text of three quotes, that begins at `i` ends; `i` when none does.
  const auto skipped = [&](std::size_t i) {
    const auto rest = text.substr(i);
    for (const auto& [open, close] : lang->block_comments) {
      if (rest.starts_with(open)) return past(close, i + open.size());
    }
    const bool word_start = i == 0 || std::isspace(static_cast<unsigned char>(text[i - 1])) != 0;
    for (const auto& mark : lang->line_comments) {
      if (rest.starts_with(mark) && (word_start || !lang->hash_comment_after_space)) return past("\n", i);
    }
    if (lang->triple_quotes && (rest.starts_with(R"(""")") || rest.starts_with("'''"))) return past(rest.substr(0, 3), i + 3);
    return i;
  };
  for (std::size_t i = 0; i <= text.size(); ++i) {
    const char c = i < text.size() ? text[i] : ' ';
    if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') {
      cur.push_back(c);
      continue;
    }
    if (!cur.empty()) out.push_back(std::move(cur));
    cur.clear();
    if (i >= text.size()) break;
    if (quote != 0) {
      if (c == '\\') ++i;
      else if (c == quote || (c == '\n' && quote != '`')) quote = 0;
      continue;
    }
    if (const auto end = skipped(i); end != i) i = end;
    else if (lang->quotes.contains(c)) quote = c;
  }
  return out;
}

}  // namespace kk::analysis::rules
