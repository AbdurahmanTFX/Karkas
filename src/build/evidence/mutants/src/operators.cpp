// Small wrong changes of a piece of code, by the words of its language.
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "kk/analysis/lexical.hpp"
#include "kk/base/text.hpp"
#include "kk/build/mutants.hpp"
#include "kk/project/lang.hpp"

namespace kk::build {

namespace {

using Range = std::pair<std::size_t, std::size_t>;
constexpr std::size_t kNone = std::string_view::npos;

bool word(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }
bool digit(char c) { return c >= '0' && c <= '9'; }

const std::set<std::string, std::less<>>& keywords() {
  static const std::set<std::string, std::less<>> k = {"if", "elif", "else", "for", "while", "switch", "return", "catch", "sizeof", "alignof", "decltype", "case", "do", "new", "delete", "throw", "not", "and", "or",
                                                       "in", "await", "yield", "co_await", "co_return", "co_yield", "with", "lambda", "print", "typeof", "match", "unless", "until", "defer", "go"};
  return k;
}

// They answer the same whatever comes first.
bool any_order(std::string_view function) {
  static const std::set<std::string, std::less<>> k = {"min", "max", "Min", "Max", "fmin", "fmax", "gcd", "lcm", "hypot", "suppress"};
  const auto at = function.find_last_of(".:");
  return k.contains(at == kNone ? function : function.substr(at + 1));
}

class Scan {
 public:
  // `value`: the text stands in a string and holds no statement.
  Scan(const project::Language& lang, std::string_view text, bool value = false) : language_(lang), lang_(lang.id), value_(value), text_(text) {
    auto parts = analysis::code_parts(lang, text);
    code_ = std::move(parts.code);
    values_ = std::move(parts.values);
    starts_.push_back(0);
    for (std::size_t i = 0; i < code_.size(); ++i) {
      if (code_[i] == '\n') starts_.push_back(i + 1);
    }
  }

  std::vector<Mutation> run(const std::vector<int>& lines) {
    for (const int line : lines) {
      if (line < 1 || static_cast<std::size_t>(line) > starts_.size()) continue;
      line_ = line;
      const auto from = starts_[static_cast<std::size_t>(line) - 1];
      const auto to = static_cast<std::size_t>(line) < starts_.size() ? starts_[static_cast<std::size_t>(line)] - 1 : code_.size();
      one_line(from, to);
    }
    for (const auto& v : values_) in_value(v, lines);
    std::ranges::stable_sort(out_, [](const Mutation& a, const Mutation& b) { return std::tie(a.from, a.to, a.text) < std::tie(b.from, b.to, b.text); });
    const auto twice = std::ranges::unique(out_, [](const Mutation& a, const Mutation& b) { return std::tie(a.from, a.to, a.text) == std::tie(b.from, b.to, b.text); });
    out_.erase(twice.begin(), twice.end());
    return std::move(out_);
  }

 private:
  // `if (...)`; the others end their condition with a word or a sign.
  [[nodiscard]] bool brackets() const {
    static const std::set<std::string, std::less<>> k = {"cpp", "java", "javascript", "typescript", "csharp", "php", "kotlin", "scala", "dart"};
    return k.contains(lang_);
  }
  [[nodiscard]] bool semicolons() const { return brackets() ? lang_ != "kotlin" && lang_ != "scala" && lang_ != "javascript" && lang_ != "typescript" : lang_ == "rust" || lang_ == "perl"; }
  [[nodiscard]] bool python() const { return lang_ == "python"; }
  [[nodiscard]] bool script() const { return lang_ == "javascript" || lang_ == "typescript"; }

  void add(std::string kind, std::size_t from, std::size_t to, std::string text, std::string shown = {}) {
    if (shown.empty()) shown = base::truncate_utf8(text_.substr(from, to - from), 100) + " -> " + base::truncate_utf8(text, 100);
    out_.push_back({std::move(kind), line_, from, to, std::move(text), base::replace_all(std::move(shown), "\n", " ")});
  }

  // `${n > 0 ? a : b}`: the same changes in what stands in a string as a value (docs/adr/0099).
  void in_value(const Range& v, const std::vector<int>& lines) {
    const auto line_of = [&](std::size_t at) { return static_cast<int>(std::ranges::upper_bound(starts_, at) - starts_.begin()); };
    const int first = line_of(v.first), last = line_of(v.second);
    std::vector<int> inside;
    for (const int line : lines) {
      if (line >= first && line <= last) inside.push_back(line - first + 1);
    }
    if (inside.empty()) return;
    for (auto& m : Scan(language_, text_.substr(v.first, v.second - v.first), true).run(inside)) {
      m.line += first - 1;
      m.from += v.first;
      m.to += v.first;
      out_.push_back(std::move(m));
    }
  }

  void one_line(std::size_t from, std::size_t to) {
    const auto code = base::trim(std::string_view(code_).substr(from, to - from));
    if (code.empty() || (lang_ == "cpp" && code.front() == '#')) return;
    if (code.starts_with("case ") || base::contains(base::to_lower(code.substr(0, code.find('('))), "assert") || code.starts_with("import ") || code.starts_with("using ")) return;
    signs(from, to);
    constants(from, to);
    headers(from, to);
    negations(from, to);
    choices(from, to);
    answers(from, to);
    arguments(from, to);
    if (!value_) statements(from, to);
  }

  [[nodiscard]] bool blank(std::size_t i) const { return i >= code_.size() || std::isspace(static_cast<unsigned char>(code_[i])) != 0; }

  // The word that begins at `i`; "" inside of one, and for what belongs to an object.
  [[nodiscard]] std::string_view word_at(std::size_t i) const {
    if (!word(code_[i]) || (i > 0 && (word(code_[i - 1]) || code_[i - 1] == '.' || code_[i - 1] == '$'))) return {};
    auto end = i;
    while (end < code_.size() && word(code_[end])) ++end;
    return std::string_view(code_).substr(i, end - i);
  }

  [[nodiscard]] Range trimmed(std::size_t a, std::size_t b) const {
    while (a < b && blank(a)) ++a;
    while (b > a && blank(b - 1)) --b;
    return {a, b};
  }

  // Strings that go over many lines: their insides are blanks, their quotes stand in the code.
  [[nodiscard]] bool in_text(char c, bool& text) const {
    if ((python() && (c == '"' || c == '\'')) || (script() && c == '`')) text = !text;
    return text;
  }

  // Where the expression that begins at `i` is over: a semicolon, a comma, the bracket around it, the end of the line.
  [[nodiscard]] std::size_t over(std::size_t i) const {
    int depth = 0;
    bool text = false;
    for (; i < code_.size(); ++i) {
      const char c = code_[i];
      if (in_text(c, text)) continue;
      if (c == '(' || c == '[' || c == '{') ++depth;
      if ((c == ')' || c == ']' || c == '}') && --depth < 0) return i;
      if (depth > 0) continue;
      if (c == ';' || c == ',') return i;
      if (c != '\n' || semicolons()) continue;
      auto last = i, next = i;
      while (last > 0 && blank(last - 1)) --last;
      while (next < code_.size() && blank(next)) ++next;
      static constexpr std::string_view kJoins = ".?:+-*/&|=<>,";
      const bool goes_on = python() ? last > 0 && code_[last - 1] == '\\'
                                    : (last > 0 && kJoins.find(code_[last - 1]) != kNone) || (next < code_.size() && kJoins.find(code_[next]) != kNone);
      if (!goes_on) return i;
    }
    return i;
  }
  // The same over what stands between commas.
  [[nodiscard]] std::size_t all_over(std::size_t i) const {
    auto end = over(i);
    while (end < code_.size() && code_[end] == ',') end = over(end + 1);
    return end;
  }

  // One sign for another. With a blank on both sides, so that no template, no arrow and no pointer is one.
  struct Sign {
    std::string_view is, becomes, kind;
  };
  static constexpr std::array<Sign, 20> kSigns{{{"===", "!==", "compare"}, {"!==", "===", "compare"}, {"<=", "<", "compare"},     {">=", ">", "compare"},     {"==", "!=", "compare"},
                                                {"!=", "==", "compare"},   {"<", "<=", "compare"},    {">", ">=", "compare"},     {"&&", "||", "logic"},      {"||", "&&", "logic"},
                                                {"and", "or", "logic"},    {"or", "and", "logic"},    {"+=", "-=", "arithmetic"}, {"-=", "+=", "arithmetic"}, {"*=", "/=", "arithmetic"},
                                                {"/=", "*=", "arithmetic"}, {"+", "-", "arithmetic"}, {"-", "+", "arithmetic"},   {"*", "/", "arithmetic"},   {"/", "*", "arithmetic"}}};

  void signs(std::size_t from, std::size_t to) {
    for (auto i = from + 1; i < to; ++i) {
      if (const auto* s = sign(i, to)) {
        add(std::string(s->kind), i, i + s->is.size(), std::string(s->becomes), around(i, s->is.size(), s->becomes, from, to));
        i += s->is.size();
      }
    }
  }

  [[nodiscard]] const Sign* sign(std::size_t i, std::size_t to) const {
    if (i == 0 || code_[i - 1] != ' ') return nullptr;
    const auto before = trimmed(0, i).second;
    if (before == 0 || std::string_view("{};").find(code_[before - 1]) != kNone) return nullptr;  // nothing stands on its left
    for (const auto& s : kSigns) {
      if (i + s.is.size() < to && std::string_view(code_).substr(i, s.is.size()) == s.is && code_[i + s.is.size()] == ' ') return &s;
    }
    return nullptr;
  }

  // "i < n -> i <= n"
  [[nodiscard]] std::string around(std::size_t at, std::size_t size, std::string_view other, std::size_t from, std::size_t to) const {
    auto left = at, right = at + size;
    while (left > from && std::string_view("(;,{&|?:").find(code_[left - 1]) == kNone) --left;
    while (right < to && std::string_view(");,{&|?:").find(code_[right]) == kNone) ++right;
    const auto a = text_.substr(left, at - left), b = text_.substr(at + size, right - at - size);
    const auto old = std::string(base::trim(text_.substr(left, right - left)));
    return old + " -> " + std::string(base::trim(std::string(a) + std::string(other) + std::string(b)));
  }

  void constants(std::size_t from, std::size_t to) {
    for (auto i = from; i < to; ++i) {
      if (!word(code_[i]) || (i > 0 && (word(code_[i - 1]) || code_[i - 1] == '.' || code_[i - 1] == '\'' || code_[i - 1] == '$'))) continue;
      auto end = i;
      while (end < to && word(code_[end])) ++end;
      const auto w = std::string_view(code_).substr(i, end - i);
      if (std::ranges::all_of(w, digit) && w.size() < 18 && (end == to || (code_[end] != '\'' && !(code_[end] == '.' && end + 1 < to && (word(code_[end + 1]) || code_[end + 1] == ' '))))) {
        long long n = 0;
        std::from_chars(w.data(), w.data() + w.size(), n);
        add("constant", i, end, n == 1 ? "0" : std::to_string(n + 1));
      } else if (w == "true" || w == "True") {
        add("constant", i, end, w == "true" ? "false" : "False");
      } else if (w == "false" || w == "False") {
        add("constant", i, end, w == "false" ? "true" : "True");
      }
      i = end;
    }
  }

  // The closing bracket of the one at `open`.
  [[nodiscard]] std::size_t closing(std::size_t open) const {
    int depth = 0;
    for (auto i = open; i < code_.size(); ++i) {
      const char c = code_[i];
      if (c == '(' || c == '[' || c == '{') ++depth;
      if ((c == ')' || c == ']' || c == '}') && --depth == 0) return i;
    }
    return kNone;
  }

  // The pieces between the semicolons that stand inside no bracket.
  [[nodiscard]] std::vector<Range> pieces(Range r) const {
    std::vector<Range> out{{r.first, r.second}};
    int depth = 0;
    for (auto i = r.first; i < r.second; ++i) {
      const char c = code_[i];
      if (c == '(' || c == '[' || c == '{') ++depth;
      if (c == ')' || c == ']' || c == '}') --depth;
      if (c == ';' && depth == 0) {
        out.back().second = i;
        out.emplace_back(i + 1, r.second);
      }
    }
    for (auto& [a, b] : out) {
      while (a < b && std::isspace(static_cast<unsigned char>(code_[a])) != 0) ++a;
      while (b > a && std::isspace(static_cast<unsigned char>(code_[b - 1])) != 0) --b;
    }
    return out;
  }

  // What a keyword at `at` asks: (inside the brackets), or up to the sign that opens its body.
  [[nodiscard]] std::optional<Range> asked(std::size_t after, std::size_t to) const {
    auto i = after;
    while (i < to && code_[i] == ' ') ++i;
    if (i == to) return std::nullopt;
    if (brackets()) {
      if (code_[i] != '(') return std::nullopt;
      const auto end = closing(i);
      return end == kNone ? std::nullopt : std::optional(Range(i + 1, end));
    }
    const auto line = std::string_view(code_).substr(i, to - i);
    auto end = python() ? line.rfind(':') : lang_ == "lua" || lang_ == "ruby" ? line.rfind(" then") : line.rfind('{');
    if (end == kNone && lang_ == "ruby") end = line.size();
    return end == kNone ? std::nullopt : std::optional(Range(i, i + end));
  }

  void headers(std::size_t from, std::size_t to) {
    for (auto i = from; i < to; ++i) {
      if (!word(code_[i]) || (i > 0 && (word(code_[i - 1]) || code_[i - 1] == '.'))) continue;
      auto end = i;
      while (end < to && word(code_[end])) ++end;
      const auto w = std::string_view(code_).substr(i, end - i);
      if (w == "if" && python() && !base::trim(std::string_view(code_).substr(from, i - from)).empty()) {
        if (const auto r = asked_inside(end)) condition(*r);
      } else if (w == "if" || w == "elif") {
        if (const auto r = asked(end, to)) condition(pieces(*r).back());
      } else if (w == "for" || w == "while") {
        if (const auto r = asked(end, to)) loop(w == "for", pieces(*r));
      } else if (w == "range" && python() && end < to && code_[end] == '(') {
        if (const auto close = closing(end); close != kNone && close > end + 1) add("bound", close, close, " - 1", "range(... - 1)");
      }
      i = end;
    }
  }

  // `a if c else b`, `x for x in all if c`: what an `if` of Python asks that begins no line.
  [[nodiscard]] std::optional<Range> asked_inside(std::size_t after) const {
    constexpr std::size_t kLongest = 2000;
    int depth = 0;
    for (auto i = after; i < code_.size() && i < after + kLongest; ++i) {
      const char c = code_[i];
      if (c == '(' || c == '[' || c == '{') ++depth;
      const bool closed = (c == ')' || c == ']' || c == '}') && --depth < 0;
      const auto w = depth == 0 ? word_at(i) : std::string_view();
      if (closed || (depth == 0 && c == ':') || w == "else" || w == "if" || w == "for" || w == "async") return trimmed(after, i);
    }
    return std::nullopt;
  }

  // Two questions with an `and` or an `or` between them.
  [[nodiscard]] bool joined(Range r) const {
    int depth = 0;
    for (auto i = r.first; i < r.second; ++i) {
      const char c = code_[i];
      if (c == '(' || c == '[' || c == '{') ++depth;
      if (c == ')' || c == ']' || c == '}') --depth;
      if (depth > 0) continue;
      if (const auto two = std::string_view(code_).substr(i, 2); two == "&&" || two == "||" || word_at(i) == "and" || word_at(i) == "or") return true;
    }
    return false;
  }

  // "!x" -> "x". Not where a condition is nothing else: to turn that one round is the same.
  void negations(std::size_t from, std::size_t to) {
    for (auto i = from; i + 1 < to; ++i) {
      if (whole_.contains(i)) continue;
      if (code_[i] == '!') {
        const char next = code_[i + 1];
        if ((i > 0 && (word(code_[i - 1]) || code_[i - 1] == '!' || code_[i - 1] == ')' || code_[i - 1] == ']')) || !(word(next) || next == '(' || next == '$' || next == '@')) continue;
        add("logic", i, i + 1, "", "! left out: " + around(i, 1, "", from, to));
      } else if (word_at(i) == "not") {
        auto next = i + 3;
        while (next < code_.size() && blank(next)) ++next;
        if (next == i + 3 || next == code_.size() || word_at(next) == "in" || word_before(i) == "is") continue;
        add("logic", i, next, "", "not left out: " + around(i, next - i, "", from, std::max(to, next)));
      }
    }
  }

  // "a ? b : c" -> "a ? c : b"
  void choices(std::size_t from, std::size_t to) {
    static const std::set<std::string, std::less<>> kAsk = {"cpp", "java", "javascript", "typescript", "csharp", "php", "dart", "ruby", "perl"};
    if (!kAsk.contains(lang_)) return;
    for (auto i = std::max<std::size_t>(from, 1); i < to; ++i) {
      if (code_[i] != '?' || !blank(i - 1) || !blank(i + 1)) continue;
      int depth = 0, open = 0;
      auto colon = kNone;
      for (auto k = i + 1; k < code_.size() && depth >= 0 && colon == kNone; ++k) {
        const char c = code_[k];
        if (c == '(' || c == '[' || c == '{') ++depth;
        if (c == ')' || c == ']' || c == '}') --depth;
        if (depth != 0) continue;
        if (c == ';') break;
        if (c == '?' && blank(k - 1) && blank(k + 1)) ++open;
        if (c == ':' && code_[k - 1] != ':' && (k + 1 == code_.size() || code_[k + 1] != ':') && open-- == 0) colon = k;
      }
      if (colon == kNone) continue;
      const auto [a, a_end] = trimmed(i + 1, colon);
      const auto [b, b_end] = trimmed(colon + 1, over(colon + 1));
      if (a == a_end || b == b_end || text_.substr(a, a_end - a) == text_.substr(b, b_end - b)) continue;
      add("condition", a, b_end, std::string(text_.substr(b, b_end - b)) + std::string(text_.substr(a_end, b - a_end)) + std::string(text_.substr(a, a_end - a)));
    }
  }

  // "return x;" -> "return {};"
  void answers(std::size_t from, std::size_t to) {
    static const std::map<std::string, std::string, std::less<>> kNothing = {{"cpp", "{}"}, {"python", "None"}, {"javascript", "undefined"}, {"typescript", "undefined as any"}, {"php", "null"}};
    static const std::set<std::string, std::less<>> kEmpty = {"{}", "[]", "()", "\"\"", "''", "None", "undefined", "null", "nullptr", "nullopt", "std::nullopt", "NULL", "true", "false", "True", "False"};
    const auto nothing = kNothing.find(lang_);
    if (nothing == kNothing.end()) return;
    for (auto i = from; i < to; ++i) {
      if (word_at(i) != "return") continue;
      const auto [a, b] = trimmed(i + 6, all_over(i + 6));
      const auto is = std::string(text_.substr(a, b - a));
      if (is.empty() || is.front() == ':' || kEmpty.contains(is) || std::ranges::all_of(is, digit)) continue;
      add("answer", a, b, nothing->second, "return " + base::truncate_utf8(is, 80) + " -> return " + nothing->second);
    }
  }

  void condition(Range r) {
    const auto [a, b] = r;
    if (a >= b || std::string_view(code_).substr(a, b - a).starts_with("let ")) return;
    for (auto i = a; i < b; ++i) {  // it declares or assigns something
      if (code_[i] == '=' && (i + 1 == b || code_[i + 1] != '=') && (i == a || std::string_view("=!<>").find(code_[i - 1]) == kNone)) return;
    }
    if (!joined(r)) whole_.insert(a);
    const auto old = std::string(text_.substr(a, b - a));
    const bool says_not = python() || lang_ == "lua" || lang_ == "ruby";
    const auto text = (says_not ? "not (" : "!(") + old + ")";
    add("condition", a, b, text);
  }

  void loop(bool is_for, const std::vector<Range>& parts) {
    if (is_for && parts.size() < 3) return;
    const auto [a, b] = is_for ? parts[1] : parts.back();
    for (auto i = a + 1; i < b; ++i) {
      const auto* op = sign(i, b);
      if (op == nullptr || op->kind != "compare" || op->is == "==" || op->is == "===") continue;
      auto end = i + op->is.size();
      int depth = 0;
      for (; end < b; ++end) {
        const char c = code_[end];
        if (c == '(' || c == '[') ++depth;
        if (c == ')' || c == ']') --depth;
        if (depth < 0 || (depth == 0 && (c == '&' || c == '|'))) break;
      }
      while (end > i && code_[end - 1] == ' ') --end;
      add("bound", end, end, " - 1", std::string(text_.substr(a, end - a)) + " -> " + std::string(text_.substr(a, end - a)) + " - 1");
      return;
    }
  }

  // The word that ends before `at`, blanks between them; "" when something else stands there.
  [[nodiscard]] std::string_view word_before(std::size_t at) const {
    while (at > 0 && code_[at - 1] == ' ') --at;
    auto start = at;
    while (start > 0 && word(code_[start - 1])) --start;
    return std::string_view(code_).substr(start, at - start);
  }

  void arguments(std::size_t from, std::size_t to) {
    for (auto i = from + 1; i < to; ++i) {
      if (code_[i] != '(' || !word(code_[i - 1])) continue;
      const auto a = i + 1;
      auto a_end = a;
      while (a_end < to && word(code_[a_end])) ++a_end;
      if (a_end == a || digit(code_[a]) || !std::string_view(code_).substr(a_end).starts_with(", ")) continue;
      const auto b = a_end + 2;
      auto b_end = b;
      while (b_end < to && word(code_[b_end])) ++b_end;
      if (b_end == b || digit(code_[b]) || b_end == to || (code_[b_end] != ')' && code_[b_end] != ',')) continue;
      const auto first = std::string(text_.substr(a, a_end - a)), second = std::string(text_.substr(b, b_end - b));
      auto name = i;
      while (name > from && (word(code_[name - 1]) || code_[name - 1] == ':' || code_[name - 1] == '.')) --name;
      const auto called = std::string_view(code_).substr(name, i - name);
      if (first == second || keywords().contains(called) || any_order(called)) continue;
      const auto before = word_before(name);  // "int f(a, b)" and "def f(a, b)" say what f is
      if (!before.empty() && !keywords().contains(before) && name > from && code_[name - 1] == ' ') continue;
      auto after = closing(i);
      if (after == kNone) continue;
      do ++after;
      while (after < to && code_[after] == ' ');
      if (after < code_.size() && code_[after] == '{') continue;  // a method and its body
      add("arguments", a, b_end, second + ", " + first);
    }
  }

  // Statements that could be left out: those a line begins with, and those after a `{` or `;` in it.
  void statements(std::size_t from, std::size_t to) {
    if (python() && base::trim(std::string_view(code_).substr(from, to - from)).starts_with("@")) return;  // a decorator
    auto skip = [&](std::size_t i) {
      while (i < to && (code_[i] == ' ' || code_[i] == '\t')) ++i;
      return i;
    };
    auto before = from;
    while (before > 0 && std::isspace(static_cast<unsigned char>(code_[before - 1])) != 0) --before;
    static const std::set<std::string, std::less<>> kGoOn = {"and", "or", "not", "in", "is", "if"};
    const bool goes_on = before > 0 && (std::string_view(",(=+-*/&|<>?\\.[").find(code_[before - 1]) != kNone || kGoOn.contains(word_before(before)));  // the rest of a longer one
    std::vector<std::size_t> starts;
    if (!goes_on && code_[skip(from)] != '.') starts.push_back(skip(from));
    int depth = 0;
    for (auto i = from; i < to; ++i) {
      const char c = code_[i];
      if (c == '(' || c == '[') ++depth;
      if (c == ')' || c == ']') --depth;
      if ((c == '{' || c == ';') && depth == 0 && !goes_on && !python()) starts.push_back(skip(i + 1));
    }
    for (const auto at : starts) {
      if (at < to && !call(at)) assignment(at);
    }
  }

  // From `i` over the end of a statement; none when something else follows in the line.
  [[nodiscard]] std::size_t ended(std::size_t i) const {
    if (i < code_.size() && code_[i] == ';') return i + 1;
    if (semicolons()) return kNone;
    auto rest = i;
    while (rest < code_.size() && (code_[rest] == ' ' || code_[rest] == '\r')) ++rest;
    return rest < code_.size() && code_[rest] != '\n' && code_[rest] != '}' ? kNone : i;
  }

  // Over "a.b->c(1)[2]"; `calls`: the last thing of it is a call.
  [[nodiscard]] std::size_t chain(std::size_t i, bool& calls) const {
    const auto start = i;
    calls = false;
    while (i < code_.size()) {
      const char c = code_[i];
      if (word(c) || c == ':' || c == '.' || c == '$' || c == '@') {
        calls = false;
        ++i;
      } else if (c == '-' && i + 1 < code_.size() && code_[i + 1] == '>') {
        calls = false;
        i += 2;
      } else if ((c == '(' || c == '[') && i > start) {
        const auto end = closing(i);
        if (end == kNone) return kNone;
        calls = c == '(';
        i = end + 1;
      } else {
        break;
      }
    }
    return i == start ? kNone : i;
  }

  void leave_out(const char* kind, std::size_t from, std::size_t to) {
    const std::string nothing = python() ? "pass" : script() ? ";" : brackets() || lang_ == "rust" ? "{}" : "";  // no {} between the fields of a class
    add(kind, from, to, nothing, base::truncate_utf8(text_.substr(from, to - from), 80) + " -> nothing");
  }

  // One call whose answer nobody takes.
  bool call(std::size_t start) {
    if (digit(code_[start])) return false;
    bool calls = false;
    const auto end = chain(start, calls);
    if (end == kNone || !calls) return false;
    auto name = start;
    while (name < end && word(code_[name])) ++name;
    if (keywords().contains(std::string_view(code_).substr(start, name - start))) return false;
    const auto over = ended(end);
    if (over == kNone) return false;
    leave_out("call", start, over);
    return true;
  }

  // "x.y = z;", "s += a;". A declaration has a type or a word before the name; where nothing tells them apart only what
  // belongs to an object counts.
  void assignment(std::size_t start) {
    auto i = start;
    while (i < code_.size() && code_[i] == '*') ++i;
    if (i == code_.size() || digit(code_[i])) return;
    bool calls = false;
    auto end = chain(i, calls);
    if (end == kNone || calls) return;
    const auto target = std::string_view(code_).substr(i, end - i);
    static const std::set<std::string, std::less<>> kNoDeclarations = {"python", "ruby", "php", "perl", "lua", "shell", "bash"};
    if (kNoDeclarations.contains(lang_) && target.find_first_of(".[") == kNone && !base::contains(target, "->")) return;
    while (end < code_.size() && code_[end] == ' ') ++end;
    static constexpr std::array<std::string_view, 11> kSet{"<<=", ">>=", "+=", "-=", "*=", "/=", "%=", "|=", "&=", "^=", "="};
    const auto op = std::ranges::find_if(kSet, [&](std::string_view o) { return std::string_view(code_).substr(end).starts_with(o); });
    if (op == kSet.end() || end + op->size() >= code_.size() || code_[end + op->size()] == '=') return;
    const auto last = all_over(end + op->size());
    if (last == code_.size() || (code_[last] != ';' && code_[last] != '\n')) return;
    if (const auto to = ended(last); to != kNone) leave_out("assignment", start, to);
  }

  const project::Language& language_;
  std::string lang_;
  bool value_;
  std::string_view text_;
  std::string code_;  // the text without its comments and what stands in strings
  std::vector<Range> values_;  // what stands in its strings and is code
  std::vector<std::size_t> starts_;
  int line_ = 0;
  std::set<std::size_t> whole_;  // where conditions of one question begin
  std::vector<Mutation> out_;
};

}  // namespace

std::vector<Mutation> mutations_of(const project::Language& lang, std::string_view text, const std::vector<int>& lines) { return Scan(lang, text).run(lines); }

std::string mutated(std::string_view text, const Mutation& m) { return std::string(text.substr(0, m.from)) + m.text + std::string(text.substr(m.to)); }

}  // namespace kk::build
