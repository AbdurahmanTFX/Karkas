// A file of any other language cut into definitions: its symbols say where they start, project::Cuts where they end.
#include <algorithm>
#include <cctype>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "definitions.hpp"
#include "kk/analysis/lexical.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/text.hpp"
#include "kk/project/piece.hpp"

namespace kk::analysis {

namespace {

bool blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$' || (static_cast<unsigned char>(c) & 0x80U) != 0; }

// Where the layout is code, the depth of a line counts.
bool by_indent(const std::string& lang) {
  static const std::set<std::string> kLangs = {"python", "nim", "haskell", "fsharp", "ocaml"};
  return kLangs.contains(lang);
}

struct Lines {
  std::string code;   // no comments, no insides of strings
  std::string plain;  // no comments
  std::string names;  // the code, and the values in its strings
  std::vector<std::size_t> starts{0};

  [[nodiscard]] int count() const { return static_cast<int>(starts.size()); }
  [[nodiscard]] std::pair<std::size_t, std::size_t> span(int line) const {  // 1-based, without the line break
    const auto from = starts[static_cast<std::size_t>(line - 1)];
    auto to = line < count() ? starts[static_cast<std::size_t>(line)] - 1 : code.size();
    if (to > from && code[to - 1] == '\n') --to;
    return {from, to};
  }
  [[nodiscard]] std::string_view text(const std::string& of, int line) const {
    const auto [a, b] = span(line);
    return std::string_view(of).substr(a, b - a);
  }
};

// The code of some lines as its hash sees it: comments, blank lines and the space between tokens are gone, strings stay.
class Reduced {
 public:
  Reduced(const Lines& lines, const std::string& quotes, bool indent) : l_(lines), quotes_(quotes), indent_(indent) {}

  void add(int line, std::string_view own) {
    const auto [from, to] = l_.span(line);
    bool any = false;
    std::size_t depth = 0;
    for (auto i = from; i < to; ++i) {
      const char c = l_.plain[i];
      const char m = l_.code[i];
      if (open_ != '\0') {  // in a string every character counts
        out_ += c;
        if (m == open_) open_ = '\0';
        any = true;
        continue;
      }
      if (blank(c)) {
        if (!any) depth += c == '\t' ? 8 : 1;
        continue;
      }
      if (!any && indent_) {
        if (base_ == std::string::npos) base_ = depth;
        out_ += "\n" + std::to_string(depth > base_ ? depth - base_ : 0) + ":";
      }
      any = true;
      if (word_char(c) && (i == from || !word_char(l_.plain[i - 1]))) {
        auto end = i;
        while (end < to && word_char(l_.plain[end])) ++end;
        const auto word = std::string_view(l_.plain).substr(i, end - i);
        if (!out_.empty() && word_char(out_.back())) out_ += ' ';
        out_ += word == own && !own.empty() ? std::string_view("\x02") : word;
        named = true;
        i = end - 1;
        continue;
      }
      if (quotes_.find(m) != std::string::npos) {
        open_ = m;
        named = true;
      }
      out_ += c;
    }
    if (open_ != '\0') out_ += '\n';
  }
  [[nodiscard]] std::string hash() const { return base::xxh3_hex(out_); }

  bool named = false;  // there is more than punctuation

 private:
  const Lines& l_;
  const std::string& quotes_;
  const bool indent_;
  std::string out_;
  std::size_t base_ = std::string::npos;
  char open_ = '\0';
};

}  // namespace

bool defines_next(std::string_view before) {
  static constexpr std::string_view kWords[] = {"def", "function", "func", "fun", "fn", "sub"};
  auto end = before.size();
  while (end > 0 && (blank(before[end - 1]) || before[end - 1] == '*')) --end;  // function* steps()
  auto from = end;
  while (from > 0 && word_char(before[from - 1])) --from;
  return end < before.size() && (from == 0 || before[from - 1] != '.') && std::ranges::find(kWords, before.substr(from, end - from)) != std::end(kWords);
}

namespace {

// Names in the code of a definition: calls, and what it uses beside them.
void names_of(const Lines& l, const std::vector<int>& lines, std::string_view own, bool function, DefFact& out) {
  static const std::set<std::string, std::less<>> kWords = {
      "if",     "else",   "elif",   "for",      "while",  "return", "def",    "class",  "function", "in",     "and",     "or",      "not",    "is",       "import",
      "from",   "as",     "with",   "try",      "except", "catch",  "finally", "raise", "throw",    "new",    "switch",  "case",    "default", "break",   "continue",
      "pass",   "lambda", "const",  "let",      "var",    "static", "public", "private", "protected", "void", "int",     "string",  "bool",   "true",     "false",
      "null",   "nil",    "None",   "True",     "False",  "self",   "this",   "end",    "do",       "then",   "local",   "func",    "fn",     "struct",   "interface",
      "type",   "enum",   "async",  "await",    "yield",  "del",    "global", "nonlocal", "assert", "export", "extends", "typeof",  "instanceof", "undefined", "super",
      "range",  "len",    "print",  "sub",      "my",     "our",    "use",    "require", "package", "module", "begin",   "rescue",  "unless", "until",    "match"};
  std::set<std::string> calls, uses, locals;
  bool header = function;  // the brackets after the name of a function hold its parameters
  int depth = 0;
  for (const int n : lines) {
    const auto s = l.text(l.names, n);
    bool binding = false;  // after for, let, var: names of its own
    for (std::size_t i = 0; i < s.size(); ++i) {
      const char c = s[i];
      if (c == '(') ++depth;
      if (c == ')' && --depth <= 0) header = false;
      if (!word_char(c) || std::isdigit(static_cast<unsigned char>(c)) != 0) {
        if (std::isdigit(static_cast<unsigned char>(c)) != 0) {
          while (i + 1 < s.size() && (word_char(s[i + 1]) || s[i + 1] == '.')) ++i;
        }
        if (c == '=' || c == ':') binding = false;
        continue;
      }
      auto end = i;
      while (end < s.size() && word_char(s[end])) ++end;
      const std::string word(s.substr(i, end - i));
      auto after = end;
      while (after < s.size() && blank(s[after])) ++after;
      const char next = after < s.size() ? s[after] : '\0';
      // What stands before: "x." or "x::".
      std::string on;
      bool member = false, scoped = false;
      if (i >= 1 && (s[i - 1] == '.' || (i >= 2 && s[i - 1] == '>' && s[i - 2] == '-') || (i >= 2 && s[i - 1] == ':' && s[i - 2] == ':'))) {
        scoped = s[i - 1] == ':';
        member = !scoped;
        auto k = i - (s[i - 1] == '.' ? 1 : 2);
        const auto stop = k;
        while (k > 0 && word_char(s[k - 1])) --k;
        on = std::string(s.substr(k, stop - k));
      }
      const bool inner = next == '(' && word != own && defines_next(s.substr(0, i));  // a function in this one
      i = end - 1;
      if (inner) {
        locals.insert(word);
        continue;
      }
      if (word == "for" || word == "let" || word == "var" || word == "const" || word == "local" || word == "my") {
        binding = true;
        continue;
      }
      if (word == "in" || word == "of") binding = false;
      if (kWords.contains(word)) continue;
      if (next == '(' && !(header && depth == 0 && word == own)) {
        if (member) calls.insert((on == "self" || on == "this" || on == "$this" ? "this" : on) + "." + word);
        else if (scoped) calls.insert(on + "::" + word);
        else calls.insert(word);
        continue;
      }
      if (member || scoped) continue;
      if ((header && depth > 0 && next != '.') || binding || (depth == 0 && next == '=' && after + 1 < s.size() && s[after + 1] != '=' && s[after + 1] != '>')) locals.insert(word);
      else uses.insert(word);
    }
  }
  locals.insert(std::string(own));
  for (const auto& c : calls) {
    if (!locals.contains(c)) out.calls.push_back(c);
  }
  for (const auto& u : uses) {
    if (!locals.contains(u)) out.uses.push_back(u);
  }
}

bool is_import(std::string_view line) {
  for (std::string_view w : {"import ", "from ", "require ", "require_relative ", "use ", "using ", "open ", "package ", "source ", "library("}) {
    if (line.starts_with(w)) return true;
  }
  return (line.starts_with("const ") || line.starts_with("local ") || line.starts_with("var ")) && base::contains(line, "require(");
}

}  // namespace

void lexical_definitions(const project::Language& lang, std::string_view text, std::string_view file, FileFacts& out) {
  Lines l{mask_code(lang, text, true), mask_code(lang, text, false), code_with_values(lang, text), {0}};
  for (std::size_t i = 0; i + 1 < l.code.size(); ++i) {
    if (l.code[i] == '\n') l.starts.push_back(i + 1);
  }
  const bool indent = by_indent(lang.id);
  const std::string_view between = lang.id == "cpp" || lang.id == "rust" || lang.id == "php" || lang.id == "perl" ? "::" : ".";
  const project::Cuts cuts(text, std::string(file));

  // The end of a statement: its line, and the ones its brackets go on to.
  auto statement_end = [&](int line) {
    int depth = 0;
    for (int n = line; n <= l.count(); ++n) {
      for (const char c : l.text(l.code, n)) {
        if (c == '(' || c == '[' || c == '{') ++depth;
        if (c == ')' || c == ']' || c == '}') --depth;
      }
      if (depth <= 0) return n;
    }
    return line;
  };
  struct Found {
    DefFact fact;
    std::string own;
    bool function = false;
    std::vector<std::pair<int, int>> holes;
  };
  std::vector<Found> found;
  for (const auto& s : out.symbols) {
    if (s.kind == "command" || s.line < 1 || s.line > l.count()) continue;
    Found d;
    d.own = s.name.substr(s.name.find_last_of(":.") == std::string::npos ? 0 : s.name.find_last_of(":.") + 1);
    d.function = s.kind == "function" || s.kind == "method";
    if (d.own.empty() || !base::contains(l.text(l.code, s.line), d.own)) continue;  // named in a comment, or by its place
    int to = cuts.end_of(s.line, d.own);
    if (to == 0 && !d.function) to = statement_end(s.line);
    if (to == 0) continue;
    int from = s.line;
    while (from > 1 && base::trim(l.text(l.code, from - 1)).starts_with("@")) --from;  // its decorators
    d.fact.name = s.scope.empty() || s.name.find_first_of(":.") != std::string::npos ? s.name : s.scope + std::string(between) + s.name;
    d.fact.kind = d.function ? "function" : s.kind == "var" ? "data" : "type";
    d.fact.from = from;
    d.fact.to = to;
    if (!s.scope.empty()) d.fact.uses.push_back(s.scope);
    found.push_back(std::move(d));
  }
  std::ranges::stable_sort(found, [](const Found& a, const Found& b) { return a.fact.from != b.fact.from ? a.fact.from < b.fact.from : a.fact.to > b.fact.to; });
  std::vector<std::size_t> open, kept;
  std::vector<bool> taken(static_cast<std::size_t>(l.count()) + 1, false);
  for (std::size_t i = 0; i < found.size(); ++i) {
    const auto [from, to] = std::pair(found[i].fact.from, found[i].fact.to);
    while (!open.empty() && found[open.back()].fact.to < from) open.pop_back();
    if (!open.empty()) {
      auto& outer = found[open.back()];
      if (outer.function || outer.fact.from == from || to > outer.fact.to) continue;  // what lies in a function is the function's
      outer.holes.emplace_back(from, to);
    }
    for (int n = from; n <= to; ++n) taken[static_cast<std::size_t>(n)] = true;
    kept.push_back(i);
    open.push_back(i);
  }
  for (const auto i : kept) {
    auto& d = found[i];
    std::vector<int> lines;
    std::string plain;
    for (int n = d.fact.from; n <= d.fact.to; ++n) {
      if (std::ranges::any_of(d.holes, [&](const auto& h) { return n >= h.first && n <= h.second; })) continue;
      lines.push_back(n);
      plain += std::string(l.text(l.plain, n)) + "\n";
    }
    Reduced code(l, lang.quotes, indent);
    for (const int n : lines) code.add(n, d.own);
    d.fact.hash = code.hash();
    names_of(l, lines, d.own, d.function, d.fact);
    std::ranges::sort(d.fact.uses);
    d.fact.uses.erase(std::unique(d.fact.uses.begin(), d.fact.uses.end()), d.fact.uses.end());
    d.fact.flows = shared_flows(plain);
    out.defs.push_back(std::move(d.fact));
  }
  Reduced rest(l, lang.quotes, indent);
  for (int n = 1; n <= l.count(); ++n) {
    if (taken[static_cast<std::size_t>(n)] || is_import(base::trim(l.text(l.plain, n)))) continue;
    rest.add(n, {});
  }
  if (rest.named) out.rest = rest.hash();
}

}  // namespace kk::analysis
