// C and C++ as the parser can read them: without the macros that stand in a declaration and the comments in the value of a macro.
#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <functional>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cpp_macros.hpp"

namespace kk::code {

namespace {

using WordSet = std::set<std::string_view>;

constexpr auto npos = std::string_view::npos;

bool word_start(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_'; }
bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

// kind: w a word, n a number, s a string or a character, q "::", # a line of the preprocessor, else the character itself; 0 at the end.
struct Token {
  std::size_t from = 0, to = 0;
  char kind = 0;
};

// The code without its comments.
class Tokens {
 public:
  explicit Tokens(std::string_view code) : s_(code) {}
  [[nodiscard]] std::size_t at() const { return i_; }
  void go(std::size_t to) { i_ = to; }

  Token next(bool lines = false) {
    for (;;) {  // blanks, comments, and the lines of the preprocessor where they are not asked for
      while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_])) != 0) ++i_;
      if (i_ >= s_.size()) return {s_.size(), s_.size(), 0};
      const auto line = i_;
      if (s_[i_] == '#' && first_of_line()) {
        end_of_line();
        if (lines) return {line, i_, '#'};
      } else if (s_.substr(i_).starts_with("//")) {
        end_of_line();
      } else if (s_.substr(i_).starts_with("/*")) {
        const auto end = s_.find("*/", i_ + 2);
        i_ = end == npos ? s_.size() : end + 2;
      } else {
        break;
      }
    }
    const auto from = i_;
    const char c = s_[i_];
    if (word_start(c)) {
      while (i_ < s_.size() && word_char(s_[i_])) ++i_;
      const auto word = s_.substr(from, i_ - from);
      const bool quote = i_ < s_.size() && (s_[i_] == '"' || s_[i_] == '\'');
      if (quote && s_[i_] == '"' && word.ends_with('R') && word.size() < 4) return raw_string(from);
      if (quote && (word == "L" || word == "u" || word == "U" || word == "u8")) return string(from);
      return {from, i_, 'w'};
    }
    if (std::isdigit(static_cast<unsigned char>(c)) != 0) {
      while (i_ < s_.size() && (word_char(s_[i_]) || s_[i_] == '.' || s_[i_] == '\'')) ++i_;
      return {from, i_, 'n'};
    }
    if (c == '"' || c == '\'') return string(from);
    i_ += s_.substr(i_).starts_with("::") ? 2 : 1;
    return {from, i_, i_ - from == 2 ? 'q' : c};
  }

 private:
  [[nodiscard]] bool first_of_line() const {
    const auto line = i_ == 0 ? 0 : s_.rfind('\n', i_ - 1) + 1;
    return s_.substr(line, i_ - line).find_first_not_of(" \t") == npos;
  }
  void end_of_line() {  // a line that ends with a backslash goes on
    for (; i_ < s_.size() && s_[i_] != '\n'; ++i_) {
      if (s_[i_] == '\\') i_ += s_.substr(i_ + 1).starts_with("\r\n") ? 2 : 1;
    }
    i_ = std::min(i_, s_.size());
  }
  Token string(std::size_t from) {
    const char quote = s_[i_];
    for (++i_; i_ < s_.size() && s_[i_] != quote && s_[i_] != '\n'; ++i_) {
      if (s_[i_] == '\\') ++i_;
    }
    i_ = std::min(i_ + 1, s_.size());
    return {from, i_, 's'};
  }
  Token raw_string(std::size_t from) {
    const auto open = s_.find('(', i_);
    const auto close = open == npos ? npos : s_.find(")" + std::string(s_.substr(i_ + 1, open - i_ - 1)) + "\"", open);
    i_ = close == npos ? s_.size() : close + (open - i_) + 1;
    return {from, i_, 's'};
  }

  std::string_view s_;
  std::size_t i_ = 0;
};

// LIB_API, ZEXPORT: three characters or more, none of them small.
bool in_capitals(std::string_view w) {
  const auto is = [](int (*what)(int)) { return [what](char c) { return what(static_cast<unsigned char>(c)) != 0; }; };
  return w.size() > 2 && std::ranges::any_of(w, is(std::isupper)) && std::ranges::none_of(w, is(std::islower));
}

// The name of a type (BOOL, FILE) hardly has one of these words, and the name of one in small letters does not end with it: lib_api.
bool sounds_like_macro(std::string_view w) {
  static constexpr std::array<std::string_view, 17> kWords = {"API", "EXPORT", "IMPORT", "EXTERN", "CALL", "PUBLIC", "LOCAL", "HIDDEN", "INLINE", "STATIC", "DECL", "DEPRECATED", "ATTR", "NORETURN", "NODISCARD", "UNUSED", "BEGIN"};
  if (std::ranges::any_of(kWords, [&](std::string_view x) { return w.find(x) != npos; })) return true;
  w.remove_prefix(w.rfind('_') + 1);
  return std::ranges::any_of(kWords, [&](std::string_view x) {
    return std::ranges::equal(w, x, [](char a, char b) { return std::toupper(static_cast<unsigned char>(a)) == b; });
  });
}

const WordSet kPassed = {"static", "extern", "inline", "const", "volatile", "virtual", "constexpr", "consteval", "constinit", "friend", "mutable", "register", "thread_local", "_Thread_local",
                         "typename", "typedef", "final", "export", "__inline", "__inline__", "__forceinline", "_Noreturn", "__extension__", "__thread", "__cdecl", "__stdcall", "__fastcall",
                         "__thiscall", "__vectorcall", "restrict", "__restrict", "__restrict__", "__const", "_Atomic", "_Nonnull", "_Nullable"};
const WordSet kBuiltin = {"void", "bool", "char", "short", "int", "long", "float", "double", "signed", "unsigned", "auto", "wchar_t", "char8_t", "char16_t", "char32_t", "_Bool", "_Complex", "__int64",
                          "__int128", "__float128"};
const WordSet kWithParentheses = {"__attribute__", "__attribute", "__declspec", "alignas", "_Alignas", "decltype", "__asm__", "__asm", "asm"};
const WordSet kNoDeclaration = {"return", "goto", "throw", "using", "namespace", "co_return", "co_await", "co_yield", "delete", "new", "if", "else", "while", "for", "do", "switch",
                                "case", "default", "try", "sizeof", "static_assert", "concept", "requires"};
const WordSet kKeys = {"class", "struct", "union", "enum"};
const WordSet kLabels = {"public", "private", "protected"};
const WordSet kBehindParameters = {"const", "volatile", "noexcept", "throw", "override", "final", "mutable"};

// Reads what stands before the first "(", "=", "{" or ";" of each declaration: C and C++ allow one type and one name there. The words that
// are more are macros. Bodies of functions are passed over.
class Heads {
 public:
  explicit Heads(std::string& code) : code_(code), in_(code) {}

  void read() {
    for (Token t = in_.next(true); t.kind != 0; t = in_.next(true)) {
      const bool code = !scopes_.empty() && scopes_.back().code;
      if (t.kind == '#') {
        branch(view(t.from + 1, t.to));
      } else if (t.kind == '{') {
        if (!code && !over_) end('{');
        scopes_.push_back(code ? Scope{} : body_);
        start();
      } else if (t.kind == '}') {
        if (!code && !over_) macros(words_);  // Q_OBJECT }
        if (!scopes_.empty()) scopes_.pop_back();
        start();
      } else if (!code && t.kind == ';') {
        if (!over_) end(';');
        start();
      } else if (!code && !over_) {
        part(t);
      }
    }
    decide();
  }

 private:
  struct Word {
    std::size_t from = 0, to = 0;
    bool capitals = false;  // a name in capitals
    bool pointer = false;   // a * or & follows
    bool builtin = false;   // unsigned long
    bool type = false;      // surely a type: struct ring, my::code, vector<int>
  };
  struct Scope {
    std::string name;  // of the class
    bool code = true;  // the body of a function, a list of values
  };

  [[nodiscard]] std::string_view view(std::size_t from, std::size_t to) const { return std::string_view(code_).substr(from, to - from); }
  [[nodiscard]] std::string_view view(const Token& t) const { return view(t.from, t.to); }
  [[nodiscard]] std::string text(const Word& w) const { return std::string(view(w.from, w.to)); }
  [[nodiscard]] bool plain(const Word& w) const { return std::ranges::all_of(view(w.from, w.to), word_char); }
  // A "*" may stand behind a macro too: lib_code LIB_CALL *f().
  [[nodiscard]] static bool surely_type(const Word& w) { return w.type || w.builtin || (w.pointer && !w.capitals); }
  void blank(std::size_t from, std::size_t to) {
    for (auto i = from; i < to; ++i) {
      if (code_[i] != '\n') code_[i] = ' ';
    }
  }
  void macros(const std::vector<Word>& words) {
    for (const auto& w : words) {
      if (surely_type(w)) continue;
      known_.insert(text(w));
      blank(w.from, w.to);
    }
  }

  void start() {
    words_.clear();
    key_ = npos;
    enum_ = class_ = explicit_ = label_ = joined_ = over_ = false;
    body_ = {};
  }

  // Each branch of an #if begins in the scope the #if stands in: the head of a function may be there twice.
  void branch(std::string_view line) {
    line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
    if (line.starts_with("if")) {
      branches_.push_back(scopes_);
    } else if (!branches_.empty() && line.starts_with("el")) {
      scopes_ = branches_.back();
    } else if (!branches_.empty() && line.starts_with("endif")) {
      branches_.pop_back();
    }
  }

  void part(const Token& t) {
    switch (t.kind) {
      case 'w': return word(t);
      case 's':  // extern "C"
        body_.code = false;
        return;
      case 'q':
        joined_ = !words_.empty() && words_.back().to == t.from;
        if (joined_) words_.back() = {words_.back().from, words_.back().to, false, false, false, true};
        return;
      case '<':
        if (!skip(in_, '<', '>')) over_ = true;
        else if (!words_.empty()) words_.back() = {words_.back().from, in_.at(), false, false, false, true};
        return;
      case '*':
      case '&':
        if (!words_.empty()) words_.back().pointer = true;
        return;
      case '[': {
        const auto from = in_.at();
        if (in_.next().kind == '[' && skip(in_, '[', ']') && in_.next().kind == ']') return;  // [[nodiscard]]
        in_.go(from);
        break;
      }
      case ':':
        if (label_) {  // public Q_SLOTS:
          for (const auto& w : words_) blank(w.from, w.to);
          return start();
        }
        if (key_ == npos && words_.size() == 1 && (words_[0].capitals || text(words_[0]) == "signals")) {
          blank(words_[0].from, t.to);
          return start();
        }
        break;
      case '~':  // a destructor has no type
        if (joined_) words_.pop_back();
        joined_ = false;
        macros(words_);
        words_.clear();
        return;
      case '(':
        if (macro_call()) return;
        declares_ = words_.size() > 1;
        end('(');
        parameters();
        over_ = true;
        return;
      case '=':
      case ',':
        break;
      default:
        over_ = true;
        return;
    }
    end(t.kind);
    over_ = true;
  }

  void word(const Token& t) {
    const auto w = view(t);
    if (joined_) {  // Ring::pop
      joined_ = false;
      words_.back().to = t.to;
      if (w == "operator") operator_name();
    } else if (kPassed.contains(w)) {
      return;
    } else if (w == "explicit") {
      explicit_ = true;
    } else if (kLabels.contains(w)) {
      macros(words_);
      words_.clear();
      label_ = true;
    } else if (kKeys.contains(w)) {
      if (key_ != npos) return;  // enum class
      key_ = words_.size();
      class_ = w == "class";
      enum_ = w == "enum";
    } else if (w == "template") {
      const auto from = in_.at();
      if (in_.next().kind != '<') in_.go(from);
      else if (!skip(in_, '<', '>')) over_ = true;
    } else if (kWithParentheses.contains(w)) {
      if (in_.next().kind != '(' || !skip(in_, '(', ')')) over_ = true;
      else if (w == "decltype") words_.push_back({t.from, in_.at(), false, false, false, true});
    } else if (w == "operator") {
      words_.push_back({t.from, t.to});
      operator_name();
    } else if (kNoDeclaration.contains(w)) {
      macros(words_);  // FMT_EXPORT using ...
      body_.code = w != "namespace";
      over_ = true;
    } else if (const bool builtin = kBuiltin.contains(w); builtin && !words_.empty() && words_.back().builtin) {
      words_.back().to = t.to;
    } else {
      words_.push_back({t.from, t.to, in_capitals(w), false, builtin});
    }
  }

  // operator==(...), operator()(...), operator bool()
  void operator_name() {
    Token t = in_.next();
    const auto w = view(t);
    if (t.kind == 'w' && w != "new" && w != "delete" && w != "co_await") {  // to what it converts is its type
      words_.pop_back();
      macros(words_);
    } else {
      end('(');
    }
    if (t.kind == '(') {
      in_.next();
      t = in_.next();
    }
    while (t.kind != '(' && t.kind != ';' && t.kind != '{' && t.kind != '}' && t.kind != 0) t = in_.next();
    if (t.kind == '(') parameters();
    else in_.go(t.from);
    over_ = true;
  }

  // To the end of what `open` began; false where the statement ends before.
  bool skip(Tokens& in, char open, char close) {
    int depth = 1, inside = 0;
    for (;;) {
      const auto from = in.at();
      const Token t = in.next();
      if (t.kind == 0 || (open == '<' && (t.kind == ';' || t.kind == '{' || t.kind == '}'))) {
        in.go(from);
        return false;
      }
      if (t.kind == '(') pointer_macro(in);
      if (open == '<' && (t.kind == '(' || t.kind == ')')) inside += t.kind == '(' ? 1 : -1;
      if (inside != 0) continue;
      if (t.kind == open) ++depth;
      if (t.kind == close && --depth == 0) return true;
    }
  }

  // void (LIB_CALL *hook)(int): `ahead` is behind the first "(".
  void pointer_macro(Tokens ahead) {
    const Token w = ahead.next();
    if (w.kind != 'w' || !in_capitals(view(w))) return;
    Token name = ahead.next();
    if (name.kind == '*') name = ahead.next();
    if (name.kind == 'w' && ahead.next().kind == ')' && ahead.next().kind == '(') blank(w.from, w.to);
  }

  // LIB_DEPRECATED("...") int f(), int LIB_ATTR(1) f(), LIB_PUBLIC(int) f(), int n GUARDED_BY(mu). False where "(" begins the parameters of
  // what is declared.
  bool macro_call() {
    if (words_.empty()) return false;
    const Word w = words_.back();
    if (!w.capitals && !(words_.size() == 1 && plain(w) && sounds_like_macro(text(w)))) return false;
    const auto types = std::count_if(words_.begin(), std::prev(words_.end()), [](const Word& x) { return !x.capitals || x.pointer; });
    Tokens ahead = in_;
    const bool one = one_type(in_);
    if (!skip(ahead, '(', ')')) return false;
    const auto behind = ahead.at();
    Token next = ahead.next();
    Token after = ahead.next();
    bool type_inside = false;
    const auto ends = [](const Token& t) { return t.kind == '(' || t.kind == ';' || t.kind == '=' || t.kind == '[' || t.kind == ','; };
    if (types > 1 && next.kind != '{' && !words_[words_.size() - 2].builtin && !words_[words_.size() - 2].pointer) {
      // the name stands before it
    } else if (next.kind == 'w') {
      while (in_capitals(view(next)) && after.kind == 'w') next = std::exchange(after, ahead.next());
      const auto name = view(next);
      if (kBehindParameters.contains(name) || kWithParentheses.contains(name)) return false;
      if (in_capitals(name)) {  // RING(int n) LIB_NOEXCEPT;
        if (types > 0 || after.kind == ';' || after.kind == '{' || after.kind == ':' || after.kind == '=') return false;
      } else if (types > 0) {
        if (!ends(after)) return false;
      } else {
        const bool keyword = kPassed.contains(name) || kBuiltin.contains(name) || kKeys.contains(name) || kNoDeclaration.contains(name) || name == "operator" || name == "explicit";
        type_inside = one && ends(after) && !keyword && (scopes_.empty() || name != scopes_.back().name);
      }
    } else if (next.kind == '*' || next.kind == '&') {  // LIB_PUBLIC(lib_stream) *lib_open(void);
      if (types > 0 || !one || after.kind != 'w' || !ends(ahead.next())) return false;
      type_inside = true;
    } else if (types > 0 || (next.kind != '~' && next.kind != '}')) {
      return false;
    }
    words_.pop_back();
    if (type_inside) {
      blank(w.from, in_.at());
      blank(behind - 1, behind);
    } else {
      blank(w.from, behind);
      in_.go(behind);
    }
    return true;
  }

  // What stands in the parentheses may be a type: words, "::", "*" and "&", or an instance of a template.
  bool one_type(Tokens in) {
    Token t = in.next();
    if (t.kind != 'w') return false;
    for (; t.kind != ')'; t = in.next()) {
      if (t.kind == '<' ? !skip(in, '<', '>') : t.kind != 'w' && t.kind != 'q' && t.kind != '*' && t.kind != '&') return false;
    }
    return true;
  }

  // From behind the "(" to the body or the end of the declaration: void clear() Q_DECL_OVERRIDE;
  void parameters() {
    pointer_macro(in_);
    if (!skip(in_, '(', ')')) return;
    for (;;) {
      const auto from = in_.at();
      const Token t = in_.next();
      const auto w = view(t);
      if (t.kind == '(') {
        if (!skip(in_, '(', ')')) return;
      } else if (t.kind == '&' || (t.kind == 'w' && kBehindParameters.contains(w))) {
        continue;
      } else if (t.kind == 'w' && !kNoDeclaration.contains(w) && !kWithParentheses.contains(w)) {
        Tokens ahead = in_;
        if (Tokens(ahead).next().kind == '(' && (ahead.next().kind != '(' || !skip(ahead, '(', ')'))) return;
        const auto next = Tokens(ahead).next().kind;
        if (!in_capitals(w) && (!declares_ || (next != ';' && next != '{'))) return in_.go(from);
        in_ = ahead;
        blank(t.from, in_.at());
      } else {
        return in_.go(from);
      }
    }
  }

  // The constructor of the class it stands in, or Ring::Ring.
  [[nodiscard]] bool constructor(const Word& w) const {
    const auto short_name = [](std::string_view s) {
      s = s.substr(0, s.find('<'));
      const auto q = s.rfind("::");
      return q == npos ? s : s.substr(q + 2);
    };
    const auto name = view(w.from, w.to);
    const auto q = name.rfind("::");
    if (q != npos) return short_name(name.substr(0, q)) == name.substr(q + 2);
    return !name.empty() && !scopes_.empty() && name == scopes_.back().name;
  }

  void end(char stop) {
    const bool declared = stop == ';' && class_ && std::ranges::all_of(words_, [](const Word& w) { return !w.pointer; }) && std::ranges::any_of(words_, &Word::capitals);
    if (key_ != npos && (stop == '{' || stop == ':' || declared)) return class_head();
    if (stop != '{' || !words_.empty()) body_ = {};  // extern "C" {
    if (key_ != npos && words_.size() > key_) {
      if (stop == ';' && words_.size() == key_ + 2 && words_[key_].capitals && !words_[key_].pointer) groups_.push_back({{words_[key_]}, false});  // a class declared, or a variable
      words_[key_].type = true;                                                                                  // struct STAT is one type
    }
    if (stop == '(' && !words_.empty() && (words_.back().builtin || words_.back().pointer)) words_.push_back({});  // void (*hook)(int)
    if (stop != '(' && words_.size() > 2) {  // typedef int lib_int LIB_DEPRECATED;
      const Word last = words_.back(), name = words_[words_.size() - 2], type = words_[words_.size() - 3];
      if (last.capitals && !name.capitals && !surely_type(name) && (surely_type(type) || sounds_like_macro(text(last)))) {
        macros({last});
        words_.pop_back();
      }
    }
    if (words_.size() < 2) return;
    const Word name = words_.back();
    words_.pop_back();
    if (explicit_ || constructor(name) || std::ranges::any_of(words_, surely_type)) return macros(words_);
    if (words_.size() > 1) groups_.push_back({words_, true});  // LIB_API BOOL LIB_CALL ready()
    else if (words_[0].capitals && !words_[0].pointer && stop == '(') groups_.push_back({words_, false});  // LIB_API Ring(int), or BOOL ready()
  }

  // class LIB_API Ring LIB_FINAL {
  void class_head() {
    if (words_.size() > key_) {
      auto name = std::prev(words_.end());
      for (auto w = words_.begin() + static_cast<std::ptrdiff_t>(key_); w != words_.end(); ++w) {
        if (!w->capitals) name = w;
      }
      body_.name = text(*name);
      body_.name = body_.name.substr(0, body_.name.find('<'));
      words_.erase(name);
    }
    body_.code = enum_;
    macros(words_);
  }

  // How much a word looks like a type: it does not sound like a macro, it is not in capitals, a "*" follows it.
  [[nodiscard]] int like_type(const Word& w) const {
    const auto s = view(w.from, w.to);
    return (sounds_like_macro(s) ? 0 : 8) + (w.capitals ? 0 : 4) + (w.pointer ? 2 : 0) + (s.ends_with("_t") ? 1 : 0);
  }

  // Where no word before the name is surely a type, those that are macros elsewhere in the file are it here too. Of the others one is the type.
  void decide() {
    for (auto& [g, typed] : groups_) {
      const auto known = [&](const Word& w) { return known_.contains(text(w)); };
      if (!typed || !std::ranges::all_of(g, known)) {
        std::erase_if(g, [&](const Word& w) {
          const bool macro = known(w);
          if (macro) blank(w.from, w.to);
          return macro;
        });
      }
      if (g.size() < 2) continue;
      std::size_t type = 0;  // BOOL WINAPI f(), but lib_x lib_code f()
      for (std::size_t i = 1; i < g.size(); ++i) {
        const int now = like_type(g[i]), best = like_type(g[type]);
        if (now > best || (now == best && !g[i].capitals)) type = i;
      }
      for (std::size_t i = 0; i < g.size(); ++i) {
        if (i != type) blank(g[i].from, g[i].to);
      }
    }
  }

  std::string& code_;
  Tokens in_;
  std::vector<Scope> scopes_;                 // from the outside to the inside
  std::vector<std::vector<Scope>> branches_;  // as they were at each #if
  std::vector<Word> words_;                   // the types and names of the declaration so far
  std::size_t key_ = npos;                    // how many of them stand before "class", "struct", "union" or "enum"
  bool class_ = false, enum_ = false;         // which of these it was
  bool explicit_ = false;
  bool declares_ = false;                     // a type and a name stand before the "("
  bool label_ = false;                        // public
  bool joined_ = false;                       // the next word goes on after "::"
  bool over_ = false;                         // what matters of this declaration was read
  Scope body_;                                // what its "{" begins
  std::set<std::string, std::less<>> known_;  // macros of the file
  struct Group {
    std::vector<Word> words;
    bool typed = false;  // one of them is the type
  };
  std::vector<Group> groups_;  // to be decided when the file was read
};

// Does the quote at `p` divide the digits of a number (1'000)?
bool in_number(std::string_view s, std::size_t p) {
  auto from = p;
  while (from > 0 && (std::isalnum(static_cast<unsigned char>(s[from - 1])) != 0 || s[from - 1] == '\'')) --from;
  return from < p && std::isdigit(static_cast<unsigned char>(s[from])) != 0;
}

// The comments of one #define, from `p` (after the word) to the end of its last line, which is returned.
std::size_t plain_macro(std::string& s, std::size_t p) {
  using Span = std::pair<std::size_t, std::size_t>;
  auto blank = [&](const Span& c) {
    for (auto i = c.first; i < c.second; ++i) {
      if (s[i] != '\n' && s[i] != '\r') s[i] = ' ';
      else if (s[i - 1] == ' ') s[i - 1] = '\\';  // the macro goes on after a comment of several lines
    }
  };
  std::vector<Span> last;  // comments nothing follows are read as they are
  char quote = 0;
  for (; p < s.size() && s[p] != '\n'; ++p) {
    const char c = s[p], next = p + 1 < s.size() ? s[p + 1] : '\n';
    if (c == '\\') {
      p += next == '\r' && p + 2 < s.size() ? 2 : 1;
    } else if (quote != 0) {
      if (c == quote) quote = 0;
      else if (c == '/' && next == '*') s[p] = '|';
    } else if (c == '/' && next == '/') {
      const auto end = std::min(s.find('\n', p), s.size());
      blank({p, end});
      p = end - 1;
    } else if (c == '/' && next == '*') {
      const auto end = s.find("*/", p + 2);
      last.emplace_back(p, end == std::string::npos ? s.size() : end + 2);
      p = last.back().second - 1;
    } else if (c != ' ' && c != '\t' && c != '\r') {
      for (const auto& x : last) blank(x);
      last.clear();
      if (c == '"' || (c == '\'' && !in_number(s, p))) quote = c;
    }
  }
  return p;
}

// The value of a macro is plain text to the parser: it takes a // comment for a part of it and ends it at the first "/*",
// be it in a string or before more of the value - then the rest of the line and what follows are read as code. So such
// comments are blanks before it looks. Every place stays where it was.
std::string plain_macros(std::string_view content) {
  std::string out(content);
  for (std::size_t i = 0; i < out.size(); ++i) {  // at the start of a line
    i = std::min(out.find_first_not_of(" \t", i), out.size());
    if (i < out.size() && out[i] == '#') {
      i = std::min(out.find_first_not_of(" \t", i + 1), out.size());
      if (out.compare(i, 6, "define") == 0) i = plain_macro(out, i + 6);
    }
    i = std::min(out.find('\n', i), out.size());
  }
  return out;
}

}  // namespace

std::string plain_cpp(std::string_view content) {
  auto code = plain_macros(content);
  Heads(code).read();
  return code;
}

std::string plain_cpp_version() { return "macros " __DATE__ " " __TIME__; }

}  // namespace kk::code
