#include "kk/project/piece.hpp"

#include <algorithm>
#include <set>

#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"

namespace kk::project {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$' || (static_cast<unsigned char>(c) & 0x80U) != 0; }
bool blank_char(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

struct Source {
  std::string_view text;
  std::string mask;                // the text with the content of strings and comments blanked
  std::string lang;
  std::vector<std::size_t> lines;  // offsets of the line starts
  std::vector<std::pair<int, int>> strings;  // the first and the last line of each """string""" of Python

  [[nodiscard]] int line_of(std::size_t at) const {
    return static_cast<int>(std::upper_bound(lines.begin(), lines.end(), at) - lines.begin());
  }
  [[nodiscard]] std::string_view line(const std::string_view& of, int n) const {  // 1-based, without its end
    const auto from = lines[static_cast<std::size_t>(n - 1)];
    const auto to = static_cast<std::size_t>(n) < lines.size() ? lines[static_cast<std::size_t>(n)] - 1 : of.size() - (of.ends_with('\n') ? 1 : 0);
    return of.substr(from, to - from);
  }
  [[nodiscard]] int count() const { return static_cast<int>(lines.size()); }
};

bool one_of(const std::string& lang, std::initializer_list<std::string_view> ids) {
  return std::find(ids.begin(), ids.end(), lang) != ids.end();
}

Source read_source(std::string_view text, const std::filesystem::path& file) {
  Source s;
  s.text = text;
  s.mask = std::string(text);
  const auto* l = language_of(file);
  s.lang = l == nullptr ? std::string() : l->id;
  s.lines.push_back(0);
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\n' && i + 1 < text.size()) s.lines.push_back(i + 1);
  }
  std::vector<std::string> line_comments = l == nullptr ? std::vector<std::string>{"//"} : l->line_comments;
  const bool hash_comments = std::find(line_comments.begin(), line_comments.end(), "#") != line_comments.end();
  const bool c_comments = !hash_comments && s.lang != "lua";
  const bool text_quote = one_of(s.lang, {"javascript", "typescript", "python", "ruby", "lua", "php", "bash", "perl"});  // '...' is a string
  auto blank = [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to && i < s.mask.size(); ++i) {
      if (s.mask[i] != '\n') s.mask[i] = ' ';
    }
  };
  std::size_t string_end = 0;  // of the last one; it is a value, and blank in the mask
  const auto behind_string = [&](std::size_t i) {
    return string_end > 0 && std::string_view(s.mask).substr(string_end, i - string_end).find_first_not_of(" \t\r\n") == std::string_view::npos;
  };
  for (std::size_t i = 0; i < text.size();) {
    const char c = text[i];
    const auto rest = text.substr(i);
    if (std::any_of(line_comments.begin(), line_comments.end(), [&](const std::string& m) { return rest.starts_with(m); })) {
      const auto end = std::min(text.find('\n', i), text.size());
      blank(i, end);
      i = end;
    } else if (c_comments && rest.starts_with("/*")) {
      const auto end = text.find("*/", i + 2);
      const auto to = end == std::string_view::npos ? text.size() : end + 2;
      blank(i, to);
      i = to;
    } else if (s.lang == "python" && (rest.starts_with("\"\"\"") || rest.starts_with("\'\'\'"))) {
      const auto end = text.find(rest.substr(0, 3), i + 3);
      const auto to = end == std::string_view::npos ? text.size() : end + 3;
      blank(i, to);
      s.strings.emplace_back(s.line_of(i), s.line_of(to - 1));
      i = to;
    } else if (const auto rule = c == '/' && l != nullptr && !behind_string(i) ? regex_end(*l, text, i, std::string_view(s.mask).substr(0, i)) : i; rule > i) {
      blank(i, rule);
      i = rule;
    } else if (const auto raw = l != nullptr ? raw_string(*l, text, i) : std::pair(i, i); raw.second > i) {
      blank(raw.first, raw.second);
      i = string_end = raw.second;
    } else if (c == '"' || c == '`' || c == '\'') {
      // ' is a digit separator (1'000) or the mark of a lifetime ('a) where it is no string.
      if (c == '\'' && !text_quote) {
        if (i > 0 && std::isalnum(static_cast<unsigned char>(text[i - 1])) != 0) {
          ++i;
          continue;
        }
        const auto end = text.find('\'', i + 1 < text.size() && text[i + 1] == '\\' ? i + 3 : i + 1);
        if (end == std::string_view::npos || end - i > 12 || text.substr(i, end - i).find('\n') != std::string_view::npos) {
          ++i;
          continue;
        }
      }
      std::size_t j = i + 1;
      while (j < text.size() && text[j] != c && (c == '`' || text[j] != '\n')) j += text[j] == '\\' ? 2 : 1;
      j = std::min(j, text.size());
      blank(i, j + 1);
      i = string_end = j + 1;
    } else {
      ++i;
    }
  }
  return s;
}

// The offset after the bracket that closes the one at `at`; npos when it never closes.
std::size_t after_bracket(const std::string& m, std::size_t at) {
  int depth = 0;
  for (std::size_t i = at; i < m.size(); ++i) {
    if (m[i] == '(' || m[i] == '{' || m[i] == '[') ++depth;
    if ((m[i] == ')' || m[i] == '}' || m[i] == ']') && --depth == 0) return i + 1;
  }
  return std::string::npos;
}

std::size_t skip_blank(const std::string& m, std::size_t i) {
  while (i < m.size() && blank_char(m[i])) ++i;
  return i;
}

// After the parameters of a function: the offset after its body, npos when there is none (a call, a declaration).
std::size_t after_body(const std::string& m, std::size_t i, bool cpp) {
  bool init_list = false;
  for (; i < m.size(); ++i) {
    const char c = m[i];
    if (c == '{') {
      auto last = m.find_last_not_of(" \t\r\n", i - 1);
      // `: data_{0} {`: a brace after a name of the initializer list is no body.
      if (init_list && last != std::string::npos && (word_char(m[last]) || m[last] == '>')) {
        i = after_bracket(m, i);
        if (i == std::string::npos) return i;
        --i;
        continue;
      }
      return after_bracket(m, i);
    }
    if (c == '(' || c == '[') {
      i = after_bracket(m, i);
      if (i == std::string::npos) return i;
      --i;
      continue;
    }
    if (c == '=' && i + 1 < m.size() && m[i + 1] == '>') {  // an arrow
      const auto at = skip_blank(m, i + 2);
      if (at < m.size() && m[at] == '{') return after_bracket(m, at);
      for (auto k = at; k < m.size(); ++k) {  // an expression, to the end of its statement
        if (m[k] == '(' || m[k] == '[' || m[k] == '{') {
          k = after_bracket(m, k);
          if (k == std::string::npos) return m.size();
          --k;
        } else if (m[k] == ';' || m[k] == '\n') {
          return k + (m[k] == ';' ? 1 : 0);
        }
      }
      return m.size();
    }
    if (c == ':' && cpp) {
      if (i + 1 < m.size() && m[i + 1] == ':') {
        ++i;
      } else {
        init_list = true;
      }
      continue;
    }
    if (!word_char(c) && !blank_char(c) && std::string_view(":<>,&*-|?.").find(c) == std::string_view::npos) return std::string::npos;
  }
  return std::string::npos;
}

// The header of a type goes from `from` to the brace at `brace` without ending on the way: a line break goes on only in
// brackets, after a comma or a colon, and before one of them, the brace or a word like `extends`.
bool same_header(const std::string& m, std::size_t from, std::size_t brace) {
  for (auto i = from; i < brace; ++i) {
    if (m[i] == '(' || m[i] == '[') {
      const auto end = after_bracket(m, i);
      if (end == std::string::npos || end > brace) return false;
      i = end - 1;
      continue;
    }
    if (m[i] != '\n') continue;
    const auto last = m.find_last_not_of(" \t\r\n", i);
    const auto next = skip_blank(m, i);
    const auto rest = std::string_view(m).substr(next);
    const bool goes_on = (last != std::string::npos && (m[last] == ',' || m[last] == ':')) || m[next] == '{' || m[next] == ':' || m[next] == ',' ||
                         rest.starts_with("extends ") || rest.starts_with("with ") || rest.starts_with("where ") || rest.starts_with("derives ");
    if (!goes_on) return false;
    i = next - 1;
  }
  return true;
}

std::size_t indent_of(std::string_view line) {
  std::size_t n = 0;
  for (const char c : line) {
    if (c != ' ' && c != '\t') break;
    n += c == '\t' ? 8 : 1;
  }
  return n;
}

// `fun f(x: Int): Int = x * 2` of Kotlin, `def one = 1` of Scala, from behind the name at `at`: the body is what follows the
// sign, what its brackets hold and the lines below that are set deeper than the header. npos: the header has no such sign.
std::size_t after_expression(const Source& s, std::size_t at, std::size_t i) {
  const auto& m = s.mask;
  while (i < m.size() && (m[i] != '=' || (i + 1 < m.size() && m[i + 1] == '>'))) {
    if (m[i] == '{' || m[i] == ';') return std::string::npos;
    if (m[i] == '\n') {
      i = skip_blank(m, i);
      if (i >= m.size() || (m[i] != '=' && m[i] != ':')) return std::string::npos;
    } else if (m[i] == '(' || m[i] == '[') {
      i = after_bracket(m, i);
    } else {
      i += m[i] == '=' ? 2 : 1;
    }
  }
  if (i >= m.size()) return std::string::npos;
  i = skip_blank(m, i + 1);
  if (i < m.size() && m[i] == '{') return after_bracket(m, i);
  const auto base = indent_of(s.line(m, s.line_of(at)));
  while (i < m.size()) {
    if (m[i] == '(' || m[i] == '[' || m[i] == '{') {
      i = after_bracket(m, i);
    } else if (m[i] == '\n') {
      const auto next = skip_blank(m, i);
      if (next >= m.size() || indent_of(s.line(m, s.line_of(next))) <= base) return i;
      i = next;
    } else {
      ++i;
    }
  }
  return i;
}

// The words before a name in its line.
std::vector<std::string> words_before(const Source& s, std::size_t at) {
  const auto from = s.lines[static_cast<std::size_t>(s.line_of(at) - 1)];
  std::vector<std::string> out;
  std::string word;
  for (auto i = from; i < at; ++i) {
    if (word_char(s.mask[i])) {
      word += s.mask[i];
    } else if (!word.empty()) {
      out.push_back(std::move(word));
      word.clear();
    }
  }
  if (!word.empty()) out.push_back(std::move(word));
  return out;
}

// The end of the definition whose name stands at [at, end) in a language with braces; npos when it is none.
std::size_t brace_end(const Source& s, std::size_t at, std::size_t end) {
  static const std::set<std::string> kTypes = {"class", "struct", "enum", "interface", "trait", "union", "object", "record", "impl", "type", "mod", "namespace"};
  static const std::set<std::string> kStatements = {"if", "while", "for", "switch", "match", "return", "else", "case", "await", "new", "throw", "using"};
  const auto& m = s.mask;
  const auto before = words_before(s, at);
  if (std::any_of(before.begin(), before.end(), [&](const std::string& x) { return kStatements.contains(x); })) return std::string::npos;
  const auto told = [&](std::string_view word) { return std::ranges::find(before, word) != before.end(); };
  const bool kotlin = s.lang == "kotlin" && told("fun");  // fun String.loud(): ...
  if (kotlin || (s.lang == "scala" && told("def"))) {
    if (const auto e = after_expression(s, at, end); e != std::string::npos) return e;
  }
  if (!kotlin && at > 0 && (m[at - 1] == '.' || (at > 1 && m[at - 1] == '>' && m[at - 2] == '-'))) return std::string::npos;
  const bool cpp = s.lang == "cpp";
  auto i = skip_blank(m, end);
  if (i >= m.size()) return std::string::npos;
  if (!before.empty() && kTypes.contains(before.back())) {
    const auto stop = m.find_first_of("{;", i);
    if (stop == std::string::npos || m[stop] == ';') return std::string::npos;
    // Without semicolons `type ID int` has no body: the brace found is of the next definition.
    if (one_of(s.lang, {"go", "kotlin", "scala", "swift"}) && !same_header(m, i, stop)) return std::string::npos;
    return after_bracket(m, stop);
  }
  if (m[i] == '{' && s.lang == "perl" && told("sub")) return after_bracket(m, i);
  if (m[i] == '(') {
    i = after_bracket(m, i);
    return i == std::string::npos ? i : after_body(m, i, cpp);
  }
  if (m[i] == '<' && !cpp) {  // generics: f<T>(x)
    const auto open = m.find_first_of("(;{", i);
    if (open == std::string::npos || m[open] != '(') return std::string::npos;
    i = after_bracket(m, open);
    return i == std::string::npos ? i : after_body(m, i, cpp);
  }
  const bool js = one_of(s.lang, {"javascript", "typescript"});
  if ((m[i] == '=' && i + 1 < m.size() && m[i + 1] != '=') || (js && m[i] == ':')) {
    i = skip_blank(m, i + 1);
    for (const char* word : {"async", "function", "class"}) {
      if (std::string_view(m).substr(i).starts_with(word)) i = skip_blank(m, i + std::string_view(word).size());
    }
    if (cpp && m[i] == '[') {  // a lambda
      i = after_bracket(m, i);
      return i == std::string::npos ? i : after_body(m, i, false);
    }
    if (!js) return std::string::npos;
    if (m[i] == '{' && !before.empty() && before.back() != "const" && before.back() != "let" && before.back() != "var") return std::string::npos;
    if (m[i] != '(' && !word_char(m[i])) return std::string::npos;
    if (m[i] == '(') {
      i = after_bracket(m, i);
      return i == std::string::npos ? i : after_body(m, i, false);
    }
    while (i < m.size() && word_char(m[i])) ++i;  // x => ..., function name(...)
    i = skip_blank(m, i);
    if (std::string_view(m).substr(i).starts_with("=>")) return after_body(m, i, false);
    if (i < m.size() && m[i] == '(') {
      i = after_bracket(m, i);
      if (i == std::string::npos) return i;
      const auto next = skip_blank(m, i);
      return next < m.size() && m[next] == '{' ? after_bracket(m, next) : std::string::npos;
    }
  }
  return std::string::npos;
}

// The last line of the definition that starts at `n`, in a language without braces; 0 when the line defines nothing.
int block_end(const Source& s, int n, const std::vector<std::string>& before) {
  static const std::set<std::string> kWords = {"def", "class", "function", "module", "defp", "defmodule", "macro", "struct"};
  if (before.empty() || !kWords.contains(before.back())) return 0;
  const auto base = indent_of(s.line(s.mask, n));
  if (s.lang != "python") {
    for (int k = n + 1; k <= s.count(); ++k) {
      const auto l = s.line(s.mask, k);
      if (indent_of(l) == base && base::trim(l).starts_with("end")) return k;
    }
    return n;
  }
  // The header may go over several lines: to the end of its brackets.
  const auto at = s.lines[static_cast<std::size_t>(n - 1)];
  const auto open = s.mask.find_first_of("(:", at);
  int last = n;
  if (open != std::string::npos && s.mask[open] == '(') {
    if (const auto close = after_bracket(s.mask, open); close != std::string::npos) last = s.line_of(close - 1);
  }
  // A string goes on to its last line, however little that is set in; the line it begins in counts as code.
  auto over = [&](int k) {
    for (const auto& [from, to] : s.strings) k = from <= k && to > k ? to : k;
    return k;
  };
  last = over(last);
  for (int k = last + 1; k <= s.count(); ++k) {
    const bool string = std::ranges::find(s.strings, k, &std::pair<int, int>::first) != s.strings.end();
    const auto l = s.line(string ? s.text : std::string_view(s.mask), k);
    if (base::trim(l).empty()) continue;
    if (indent_of(l) <= base) break;
    last = k = over(k);
  }
  return last;
}

// The comments, decorators and the template line right above a definition belong to it.
int with_head(const Source& s, int n) {
  while (n > 1) {
    const auto raw = base::trim(s.line(s.text, n - 1));
    const auto code = base::trim(s.line(s.mask, n - 1));
    if (raw.empty()) break;
    const bool comment = code.empty();
    if (!comment && !code.starts_with("template") && !code.starts_with("@") && !code.starts_with("[[") && !code.starts_with("#[")) break;
    --n;
  }
  return n;
}

}  // namespace

namespace {

// The last line of the definition whose name stands at [at, end); 0 when there is none.
int last_line(const Source& s, std::size_t at, std::size_t end) {
  if (one_of(s.lang, {"python", "ruby", "lua", "julia", "elixir"})) return block_end(s, s.line_of(at), words_before(s, at));
  const auto stop = brace_end(s, at, end);
  return stop == std::string::npos ? 0 : s.line_of(stop - 1);
}

}  // namespace

struct Cuts::Text {
  Source s;
};

Cuts::Cuts(std::string_view text, const std::filesystem::path& file) : text_(std::make_unique<Text>(Text{read_source(text, file)})) {}
Cuts::~Cuts() = default;

int Cuts::end_of(int line, std::string_view name) const {
  const auto& s = text_->s;
  if (name.empty() || line < 1 || line > s.count()) return 0;
  const auto from = s.lines[static_cast<std::size_t>(line - 1)];
  const auto stop = from + s.line(s.mask, line).size();
  for (auto at = s.mask.find(name, from); at != std::string::npos && at < stop; at = s.mask.find(name, at + name.size())) {
    const auto end = at + name.size();
    if ((at > 0 && word_char(s.mask[at - 1])) || (end < s.mask.size() && word_char(s.mask[end]))) continue;
    if (const int last = last_line(s, at, end); last != 0) return last;
  }
  return 0;
}

std::vector<Piece> pieces_of(std::string_view text, const std::filesystem::path& file, std::string_view name) {
  std::vector<Piece> out;
  const auto cut = name.find_last_of(":.");
  const std::string own(cut == std::string_view::npos ? name : name.substr(cut + 1));
  std::string owner(cut == std::string_view::npos ? std::string_view() : name.substr(0, cut));
  while (owner.ends_with(':') || owner.ends_with('.')) owner.pop_back();
  if (own.empty() || text.empty()) return out;
  const auto s = read_source(text, file);
  std::vector<Piece> owners;  // the classes a qualified name may lie in
  if (!owner.empty()) owners = pieces_of(text, file, owner);
  const auto owner_word = owner.substr(owner.find_last_of(":.") == std::string::npos ? 0 : owner.find_last_of(":.") + 1);
  int covered = 0;  // the last line of the piece before: what lies inside it is in it
  for (auto at = s.mask.find(own); at != std::string::npos; at = s.mask.find(own, at + own.size())) {
    const auto end = at + own.size();
    if ((at > 0 && word_char(s.mask[at - 1])) || (end < s.mask.size() && word_char(s.mask[end]))) continue;
    const int n = s.line_of(at);
    if (n <= covered) {
      // Two definitions on one line are one piece; a later one inside the piece is in it.
      continue;
    }
    if (!owner.empty()) {
      const auto before = std::string_view(s.mask).substr(0, at);
      const bool qualified = before.ends_with(owner_word + "::") || before.ends_with(owner_word + ".");
      const bool inside = std::any_of(owners.begin(), owners.end(), [&](const Piece& p) { return n > p.from && n <= p.to; });
      if (!qualified && !inside) continue;
    }
    const int last = last_line(s, at, end);
    if (last == 0) continue;
    Piece p;
    p.from = with_head(s, n);
    p.to = last;
    for (int k = p.from; k <= p.to; ++k) p.text += std::string(s.line(s.text, k)) + "\n";
    covered = last;
    out.push_back(std::move(p));
  }
  return out;
}

}  // namespace kk::project
