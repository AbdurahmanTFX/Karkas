// The values in a string are code: `${f(x)}` of JavaScript, f"{f(x)}" of Python, "$(f x)" of the shell.
#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "definitions.hpp"
#include "kk/analysis/lexical.hpp"
#include "kk/project/lang.hpp"

namespace kk::analysis {

namespace {

constexpr std::size_t npos = std::string_view::npos;
constexpr std::size_t kLongest = 20000;  // characters of a value: a sign that is never closed is looked for no further
constexpr int kDeepest = 6;              // strings in values of strings
constexpr int kNeverClosed = 100;        // signs of a value in one text that nothing closes: after so many of them none is looked for

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

// How a language writes a value into a string.
struct Syntax {
  std::string_view lang;
  std::string_view quotes;  // of the strings that may hold one
  std::string_view open;    // what stands before it
  char close;
  std::string_view letters = {};  // what may stand before the quote
  std::string_view marks = {};    // and which of these say that there are values; none: there may be in every string
  bool format = false;            // "{{" is a brace, and what follows a colon says how the value is shown
  std::size_t own = 0;            // so many characters of `open` belong to the value
};
constexpr std::array<Syntax, 15> kSyntax{{
    {"python", "\"'", "{", '}', "rRuUbBfFtT", "fFtT", true},
    {"csharp", "\"", "{", '}', "$@", "$", true},
    {"fsharp", "\"", "{", '}', "$@", "$", true},
    {"nim", "\"", "{", '}', "fmt&", "t&", true},
    {"javascript", "`", "${", '}'},
    {"typescript", "`", "${", '}'},
    {"kotlin", "\"", "${", '}'},
    {"scala", "\"", "${", '}', "sfraw", "sfw"},
    {"dart", "\"'", "${", '}'},
    {"php", "\"", "{$", '}', {}, {}, false, 1},
    {"ruby", "\"", "#{", '}'},
    {"elixir", "\"", "#{", '}'},
    {"swift", "\"", "\\(", ')'},
    {"julia", "\"", "$(", ')'},
    {"bash", "\"", "$(", ')'},
}};

const Syntax* syntax_of(const project::Language& lang) {
  const auto it = std::ranges::find(kSyntax, std::string_view(lang.id), &Syntax::lang);
  return it == kSyntax.end() ? nullptr : &*it;
}

using Span = std::pair<std::size_t, std::size_t>;

class Strings {
 public:
  Strings(const project::Language& lang, const Syntax& syntax, std::string_view text) : lang_(lang), syntax_(syntax), text_(text) {}

  struct One {
    std::size_t from = 0;  // with the letters before its quote
    std::size_t end = 0;   // behind its last quote
    Span inside;           // between its quotes
    std::vector<Span> values;
  };
  // The string whose quote stands at `quote`.
  [[nodiscard]] One at(std::size_t quote, int depth = 0) const {
    One out;
    const char c = text_[quote];
    const std::string mark(lang_.triple_quotes && text_.substr(quote, 3) == std::string(3, c) ? 3 : 1, c);
    out.from = before(quote);
    const auto raw = project::raw_string(lang_, text_, quote).second;  // where it is none: `quote`
    const auto stop = raw > quote ? std::max(text_.rfind(c, raw - 1), quote + 1) : text_.size();
    const bool values = depth < kDeepest && holds(out.from, quote) && (raw == quote || lang_.id == "csharp");
    const bool lines = raw > quote || mark.size() == 3 || runs_on(lang_, c);
    const bool escapes = raw == quote && (lang_.id != "bash" || c != '\'');
    auto i = quote + (raw > quote ? 1 : mark.size());
    while (i < stop && (raw > quote || !starts(i, mark)) && (lines || text_[i] != '\n')) {
      if (values && never_closed_ < kNeverClosed && starts(i, syntax_.open)) {
        if (syntax_.format && starts(i, "{{")) {
          i += 2;
          continue;
        }
        const auto from = i + syntax_.open.size() - syntax_.own;
        if (const auto to = closed(from, lines, depth + 1); to < stop) {
          out.values.emplace_back(from, syntax_.format ? shown(from, to, depth + 1) : to);
          i = to + 1;
          continue;
        }
        ++never_closed_;
      }
      i += escapes && text_[i] == '\\' ? 2 : 1;
    }
    if (raw > quote) {
      out.end = raw;
      out.inside = {quote + 1, stop};
      return out;
    }
    out.end = std::min(starts(i, mark) ? i + mark.size() : i, text_.size());
    out.inside = {std::min(quote + mark.size(), out.end), std::min(i, text_.size())};
    return out;
  }

 private:
  [[nodiscard]] bool starts(std::size_t i, std::string_view s) const { return i < text_.size() && text_.substr(i).starts_with(s); }

  // f"", rb"", $@"": the letters are no name.
  [[nodiscard]] std::size_t before(std::size_t quote) const {
    auto i = quote;
    while (i > 0 && quote - i < 3 && syntax_.letters.find(text_[i - 1]) != npos) --i;
    return i > 0 && word_char(text_[i - 1]) ? quote : i;
  }
  [[nodiscard]] bool holds(std::size_t from, std::size_t quote) const {
    if (syntax_.quotes.find(text_[quote]) == npos) return false;
    return syntax_.marks.empty() || text_.substr(from, quote - from).find_first_of(syntax_.marks) != npos;
  }
  [[nodiscard]] bool opens_string(std::size_t i) const {
    return lang_.quotes.find(text_[i]) != npos && (text_[i] != '\'' || i == 0 || !word_char(text_[i - 1]) || lang_.id == "python");
  }

  // Where the value from `from` on is closed; npos when it is not.
  [[nodiscard]] std::size_t closed(std::size_t from, bool lines, int depth) const {
    int open = 0;
    const auto most = std::min(text_.size(), from + kLongest);
    auto code = from;  // the end of the last code, without the space and the comments behind it
    for (auto i = from; i < most;) {
      const char c = text_[i];
      if (c == syntax_.close && open == 0) return i;
      if (c == '\n' && !lines) return npos;
      if (c == '/' && (lang_.id == "javascript" || lang_.id == "typescript")) {
        const bool rest = starts(i, "//");
        if (rest || starts(i, "/*")) {
          const auto end = rest ? text_.find('\n', i) : text_.find("*/", i + 2);
          if (end == npos) return npos;
          i = rest ? end : end + 2;
          continue;
        }
        if (const auto end = project::regex_end(lang_, text_, i, text_.substr(from, code - from)); end > i) {
          i = code = end;
          continue;
        }
      }
      if (opens_string(i)) {
        i = code = at(i, depth).end;
        continue;
      }
      if (c == '(' || c == '[' || c == '{') ++open;
      if ((c == ')' || c == ']' || c == '}') && --open < 0) return npos;
      ++i;
      if (std::isspace(static_cast<unsigned char>(c)) == 0) code = i;
    }
    return npos;
  }

  // "x:>8.2f", "x!r", "x=": x alone is code.
  [[nodiscard]] std::size_t shown(std::size_t from, std::size_t to, int depth) const {
    int open = 0;
    const bool python = lang_.id == "python";
    auto i = from;
    while (i < to) {
      const char c = text_[i];
      if (open == 0 && (c == ':' || (python && c == '!' && !starts(i, "!=")))) break;
      if (opens_string(i)) {
        i = at(i, depth).end;
        continue;
      }
      if (c == '(' || c == '[' || c == '{') ++open;
      if (c == ')' || c == ']' || c == '}') --open;
      ++i;
    }
    i = std::min(i, to);
    while (python && i > from && (text_[i - 1] == '=' || text_[i - 1] == ' ')) --i;
    return i;
  }

  const project::Language& lang_;
  const Syntax& syntax_;
  std::string_view text_;
  mutable int never_closed_ = 0;  // each one is looked for to the end of the text, by every string around it again
};

}  // namespace

std::string code_with_values(const project::Language& lang, std::string_view text) {
  const auto* syntax = syntax_of(lang);
  if (syntax == nullptr) return mask_code(lang, text, true);
  const Strings strings(lang, *syntax, text);
  return masked(lang, text, true, [&](std::size_t quote, std::string& out) {
    const auto s = strings.at(quote);
    for (auto i = s.from; i < s.end; ++i) {
      if (out[i] != '\n') out[i] = ' ';
    }
    for (const auto& [from, to] : s.values) out.replace(from, to - from, code_with_values(lang, text.substr(from, to - from)));
    return s.end;
  });
}

CodeParts code_parts(const project::Language& lang, std::string_view text) {
  const auto* syntax = syntax_of(lang);
  if (syntax == nullptr) return {mask_code(lang, text, true), {}};
  CodeParts out;
  const Strings strings(lang, *syntax, text);
  out.code = masked(lang, text, true, [&](std::size_t quote, std::string& code) {
    const auto s = strings.at(quote);
    for (auto i = s.inside.first; i < s.inside.second; ++i) {
      if (code[i] != '\n') code[i] = ' ';
    }
    out.values.insert(out.values.end(), s.values.begin(), s.values.end());
    return s.end;
  });
  return out;
}

}  // namespace kk::analysis
