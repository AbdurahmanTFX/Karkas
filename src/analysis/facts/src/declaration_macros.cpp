// Macros that stand in a declaration of C or C++: LIB_API int f(void), int LIB_CALL f(void), class LIB_API Ring { ... }.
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

#include "cpp_tokens.hpp"
#include "definitions.hpp"
#include "kk/base/text.hpp"

namespace kk::analysis {

namespace {

using WordSet = std::set<std::string_view>;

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
                         "typename", "typedef", "final", "export", "__inline", "__inline__", "__forceinline", "_Noreturn", "__extension__", "__thread", "restrict", "__restrict", "__restrict__", "__const", "_Atomic", "_Nonnull", "_Nullable"};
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
  Heads(std::string& code, Instead& instead) : code_(code), in_(code), instead_(instead) {}

  void read() {
    for (Token t = in_.next(true); t.kind != 0; t = in_.next(true)) {
      const bool code = !scopes_.empty() && scopes_.back().code;
      if (t.kind == '#') {
        branch(view(t.from + 1, t.to));
      } else if (t.kind == '{') {
        if (!code && !over_) {
          if (key_ == npos && words_.size() == 1 && words_[0].capitals && !scopes_.empty() && scopes_.back().type) block(words_[0]);
          end('{');
        }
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
    bool type = false;  // a class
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

  // LIB_A { ... } in a class. The parser can follow one of them at best, and a second one ends the class for it. So it becomes a function without a type.
  void block(const Word& w) {
    const auto name = text(w);
    auto& blocks = instead_.blocks;
    const auto known = std::ranges::find(blocks, name, [](const auto& b) { return b.second; });
    auto as = known != blocks.end() ? known->first : "$" + std::to_string(blocks.size());
    as.resize(name.size() - 2, '_');
    if (known == blocks.end() && !blocks.emplace(as, name).second) return;
    code_.replace(w.from, name.size(), as + "()");
  }

  void start() {
    words_.clear();
    attributes_.clear();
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
        if (name_in_brackets(t.from) || macro_call()) return;
        declares_ = words_.size() > 1;
        end('(');
        if (scopes_.empty() || !scopes_.back().type) old_parameters(t.from);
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
    if (t.kind == ':' && key_ != npos && !enum_) bases();
    over_ = true;
  }

  // int (f)(int a);: C keeps a macro of that name away like this. The brackets go, and it is int f(int a);
  bool name_in_brackets(std::size_t open) {
    if (words_.empty()) return false;
    const bool type = !words_.back().capitals || words_.back().pointer || (words_.size() > 1 && code_[open - 1] == ' ');
    if (!type) return false;  // LIB_TEST(a)(b), static LIB_TEST(a)(b); but LIB_API LIB_T (a)(b)
    Tokens ahead = in_;
    if (ahead.next().kind != 'w') return false;
    Token close = ahead.next();
    for (; close.kind == 'q'; close = ahead.next()) {
      if (ahead.next().kind != 'w') return false;
    }
    if (close.kind != ')' || ahead.next().kind != '(') return false;
    code_[open] = code_[close.from] = ' ';
    return true;
  }

  // class K : public LIB_BASE(A), B {: to the parser only a class can be a base, and this one is the head of a function.
  void bases() {
    std::vector<std::pair<std::size_t, std::size_t>> lists;
    Tokens ahead = in_;
    for (Token last, t = ahead.next(); t.kind != '{'; last = t, t = ahead.next()) {
      if (t.kind == 0 || t.kind == ';' || t.kind == '}' || (t.kind == '<' && !skip(ahead, '<', '>'))) return;
      if (t.kind != '(') continue;
      if (!skip(ahead, '(', ')')) return;
      if (last.kind == 'w' && view(last) != "decltype" && view(t.from, ahead.at()).find('#') == npos) lists.emplace_back(t.from, ahead.at());
    }
    for (const auto& [from, to] : lists) blank(from, to);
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
      else if (w.starts_with("__attribute") && key_ != npos && words_.size() > key_) attributes_.emplace_back(t.from, in_.at());
    } else if (w == "operator") {
      words_.push_back({t.from, t.to});
      operator_name();
    } else if (w == "requires" && constrained_class()) {
      return;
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

  // void (LIB_CALL *hook)(int), int (*LIB_CALL f(void))(int): `ahead` is behind the first "(".
  void pointer_macro(Tokens ahead) {
    Token w = ahead.next();
    const bool star = w.kind == '*';
    if (star) w = ahead.next();
    if (w.kind != 'w' || !in_capitals(view(w))) return;
    Token name = ahead.next();
    if (!star && name.kind == '*') name = ahead.next();
    if (name.kind != 'w') return;
    const Token next = ahead.next();
    if ((next.kind == ')' && ahead.next().kind == '(') || (star && next.kind == '(')) blank(w.from, w.to);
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

  // template <class T> requires C<T> && (size<T> > 1) class Ring {: on to the class.
  bool constrained_class() {
    Tokens ahead = in_;
    for (;;) {
      const auto from = ahead.at();
      const Token t = ahead.next();
      if (t.kind == 0 || t.kind == '{' || t.kind == '}' || t.kind == ';') return false;
      if ((t.kind == '(' && !skip(ahead, '(', ')')) || (t.kind == '<' && !skip(ahead, '<', '>'))) return false;
      if (t.kind == 'w' && kKeys.contains(view(t))) {
        in_.go(from);
        return true;
      }
    }
  }

  // int f(a, b) int a; char *b; {: the way of C before 1989, which the parser does not know for a function. It is given int f(int a, char *b) {,
  // each word where it stood. `open`: the place of the "(".
  void old_parameters(std::size_t open) {
    Instead::Parameters all;
    Tokens ahead = in_;
    for (char kind = ','; kind != ')'; kind = ahead.next().kind) {
      const Token name = kind == ',' ? ahead.next() : Token{};
      if (name.kind != 'w') return;
      all.emplace_back(std::string(), view(name));
    }
    const auto from = ahead.at();
    std::vector<std::size_t> ends;                          // each ";"
    std::vector<std::pair<std::size_t, std::size_t>> gone;  // of int a, *b, (*c)(); what would be no parameter: the "*" of b, and c
    for (Token t = ahead.next(); t.kind != '{'; t = ahead.next()) {
      if (t.kind != 'w' || !old_declaration(t, ahead, all, gone)) return;
      ends.push_back(t.from);
    }
    if (ends.empty() || view(from, ends.back()).find('#') != npos) return;
    blank(open + 1, from);
    for (const auto& [a, b] : gone) blank(a, b);
    for (const auto end : ends) code_[end] = ',';
    code_[ends.back()] = ')';
    for (auto& p : all) {
      if (p.first.empty()) p.first = "int";
    }
    instead_.old_heads.emplace(static_cast<std::uint32_t>(open), std::move(all));
  }

  // One declaration of such parameters, from its first word `t` to its ";", which `t` is then. Each name in it is one of `all`.
  bool old_declaration(Token& t, Tokens& in, Instead::Parameters& all, std::vector<std::pair<std::size_t, std::size_t>>& gone) const {
    const auto begin = t.from;
    std::size_t shared = npos, part = begin;  // where the type they share ends, and where this one begins
    Token name;
    std::string_view before;
    Instead::Parameters::iterator of = all.end();
    for (int depth = 0;; t = in.next()) {
      if (t.kind == 0 || t.kind == '{' || t.kind == '}' || t.kind == '=' || t.kind == 'q' || (t.kind == ';' && depth > 0)) return false;
      if (depth == 0 && (t.kind == ',' || t.kind == ';')) {
        if (of == all.end() || part == name.from) return false;  // a name without a type
        of->first = (part == begin ? std::string() : one_line(view(begin, shared)) + " ") + one_line(std::string(view(part, name.from)) + std::string(view(name.to, t.from)));
        if (part != begin) {
          const auto at = code_.find_first_not_of(" \t\r\n", part);
          if (code_[at] == '(') gone.emplace_back(part - 1, t.from);
          else gone.emplace_back(part, code_.find_first_not_of("* \t\r\n", part));
        }
        if (t.kind == ';') return true;
        part = t.to;
        of = all.end();
      }
      if (t.kind == '(' || t.kind == '[') ++depth;
      if (t.kind == ')' || t.kind == ']') --depth;
      const auto word = t.kind == 'w' ? view(t) : std::string_view();
      if (t.kind == 'w' && of == all.end() && !kKeys.contains(before)) {
        of = std::ranges::find_if(all, [&](const auto& p) { return p.second == word && p.first.empty(); });
        name = t;
      }
      if (shared == npos && (t.kind == '*' || t.kind == '(' || of != all.end())) shared = t.from;
      before = word;
    }
  }

  static std::string one_line(std::string_view text) { return base::join(base::split_ws(text), " "); }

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

  // class LIB_API Ring LIB_FINAL {, struct ring __attribute__((packed)) {
  void class_head() {
    for (const auto& [from, to] : attributes_) blank(from, to);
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
    body_.type = !enum_;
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
  Instead& instead_;
  std::vector<Scope> scopes_;                 // from the outside to the inside
  std::vector<std::vector<Scope>> branches_;  // as they were at each #if
  std::vector<Word> words_;                   // the types and names of the declaration so far
  std::vector<std::pair<std::size_t, std::size_t>> attributes_;  // those behind the name of a class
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

// LIB_TRY { ... } LIB_CATCH(...) { ... LIB_RETHROW } LIB_CATCH_END: the parser takes LIB_CATCH for the head of a function, and the class around
// it for lost. Every place stays where it was.
void plain_tries(std::string& code) {
  struct Block {
    std::size_t word = npos;  // where its LIB_TRY stands
    bool caught = false;      // it is of a LIB_CATCH
  };
  const auto ends_with = [&](const Token& t, std::string_view what) {
    const auto w = std::string_view(code).substr(t.from, t.to - t.from);
    return t.kind == 'w' && in_capitals(w) && w.ends_with(what) && w.size() > what.size() && w[w.size() - what.size() - 1] == '_';
  };
  const auto write = [&](const Token& t, std::string_view what) { code.replace(t.from, t.to - t.from, std::string(what) + std::string(t.to - t.from - what.size(), ' ')); };
  static const WordSet kNamed = {"class", "struct", "union", "enum", "namespace"};
  std::vector<Block> open;
  std::vector<std::pair<Token, std::string_view>> found;
  Tokens in(code);
  bool named = false;  // by the word before it
  for (Token t = in.next(); t.kind != 0; t = in.next()) {
    const bool is_name = std::exchange(named, t.kind == 'w' && kNamed.contains(std::string_view(code).substr(t.from, t.to - t.from)));
    if (t.kind == '{') {
      open.emplace_back();
    } else if (t.kind == '}' && !open.empty()) {
      const auto block = open.back();
      open.pop_back();
      if (block.word == npos && !block.caught) continue;
      const auto behind = in.at();
      const Token word = in.next();
      bool caught = ends_with(word, "CATCH") && in.next().kind == '(';
      for (int depth = 1; caught && depth > 0;) {
        const auto kind = in.next().kind;
        if (kind == '(') ++depth;
        if (kind == ')') --depth;
        caught = kind != 0 && kind != '{' && kind != '}' && kind != ';';
      }
      if (caught && in.next().kind == '{') {
        if (!block.caught) found.push_back({{block.word, block.word, 'w'}, "try"});
        found.push_back({word, "catch"});
        open.push_back({.caught = true});
        continue;
      }
      if (block.caught && ends_with(word, "CATCH_END")) found.push_back({word, ""});
      else if (block.caught && ends_with(word, "END_CATCH")) found.push_back({word, ""});
      in.go(behind);
    } else if (!is_name && ends_with(t, "TRY")) {
      const auto behind = in.at();
      if (in.next().kind == '{') open.push_back({.word = t.from});
      else in.go(behind);
    } else if (ends_with(t, "RETHROW") && std::ranges::any_of(open, &Block::caught)) {
      const auto behind = in.at();
      const auto next = in.next().kind;
      if (next == '}' || next == ';') found.push_back({t, next == '}' ? "throw;" : "throw"});
      in.go(behind);
    }
  }
  for (auto& [t, as] : found) {
    while (t.to < code.size() && word_char(code[t.to])) ++t.to;
    write(t, as);
  }
}

// What the open braces hold. In a class LIB_SETUP { ... } is a function, in a list of values LIB_ROW is one of them.
class Braces {
 public:
  void take(const Token& t, std::string_view word) {
    const bool outside = round_ == 0 && angle_ == 0;
    if (t.kind == '{') {
      const bool inner = values() && before_ != ')' && before_ != ']';
      if (before_ == '=' || before_ == ',' || before_ == '(' || (before_ == ']' && array_) || inner) open_.push_back(Open::values);
      else open_.push_back(type_ && !function_ && !(loud_call_ && before_ == ')') ? Open::members : Open::statements);
    }
    if (t.kind == '}' && !open_.empty()) open_.pop_back();
    if (t.kind == '{' || t.kind == '}' || t.kind == ';') {
      type_ = function_ = loud_call_ = base_ = arrow_ = false;
      round_ = angle_ = words_ = 0;
    } else if (t.kind == '(') {
      if (type_ && outside && !base_ && words_ > 1 && before_ == 'w' && !kWithParentheses.contains(last_)) (in_capitals(last_) ? loud_call_ : function_) = true;  // struct R f(
      ++round_;
    } else if (t.kind == ')') {
      round_ = std::max(round_ - 1, 0);
    } else if (t.kind == '<' && round_ == 0 && last_ != "operator") {
      ++angle_;
    } else if (t.kind == '>' && round_ == 0) {
      arrow_ = before_ == '-';
      if (!arrow_) angle_ = std::max(angle_ - 1, 0);
    } else if (t.kind == '[') {
      array_ = (before_ == 'w' && words_ > 1 && !kNoName.contains(last_)) || (before_ == ']' && array_);
    } else if (t.kind == '=' && outside) {
      words_ = 0;
    } else if (t.kind == ':' && outside) {
      base_ = true;
    } else if (t.kind == 'w' && outside) {
      ++words_;
      if (kTypes.contains(word) && !type_ && !arrow_ && last_ != "operator") {
        type_ = true;
        base_ = false;
        words_ = 0;
      }
      function_ = function_ || (type_ && word == "operator");
    }
    if (t.kind == 'w') last_ = word;
    else if (t.kind != '(') last_ = {};
    before_ = word == "return" ? '=' : t.kind;
  }
  // The macro that was taken is a statement.
  void end() { before_ = ';'; }
  [[nodiscard]] bool statements() const { return !open_.empty() && open_.back() == Open::statements; }
  [[nodiscard]] char before() const { return before_; }

 private:
  enum class Open { statements, members, values };
  static inline const WordSet kTypes = {"class", "struct", "union", "enum"};
  static inline const WordSet kNoName = {"return", "co_return", "co_yield", "co_await", "throw", "and", "or", "not", "else", "do", "case"};  // before a lambda
  [[nodiscard]] bool values() const { return !open_.empty() && open_.back() == Open::values; }

  std::vector<Open> open_;
  // Since the statement began: class, struct, ...; struct R f(; struct R LIB_F(; class K :; f() ->; the last [ belongs to a name
  bool type_ = false, function_ = false, loud_call_ = false, base_ = false, arrow_ = false, array_ = false;
  int round_ = 0, angle_ = 0, words_ = 0;
  std::string_view last_;  // word
  char before_ = ';';      // the first ";" is the beginning of the file
};

// LIB_BEGIN_THREADS, a statement of its own without a ";": the parser takes it for the type of what follows, and the function ends there.
void end_statements(std::string& code) {
  static const WordSet kNext = {"if", "for", "while", "do", "switch", "return", "goto", "break", "continue", "try", "case", "default"};
  const auto view = [&](const Token& t) { return std::string_view(code).substr(t.from, t.to - t.from); };
  const auto loud = [&](const Token& t) {  // LIB_LOCK, Lib_LOCK
    const auto w = view(t);
    const auto cut = w.find('_');
    return t.kind == 'w' && (in_capitals(w) || (cut != npos && cut > 0 && in_capitals(w.substr(cut + 1))));
  };
  const auto begins_line = [&](const Token& t) {
    const auto line = code.rfind('\n', t.from);
    return line != npos && code.find_first_not_of(" \t", line + 1) == t.from;
  };
  std::vector<Token> found;
  Braces braces;
  Tokens in(code);
  Token t = in.next();
  while (t.kind != 0) {
    const Token next = in.next();
    const char before = braces.before();
    const bool begins = before == ';' || before == '{' || before == '}';
    const bool goes_on = next.kind == '{' || (next.kind == '}' && before != '{') || (next.kind == 'w' && kNext.contains(view(next)));
    const bool alone = t.kind == 'w' && begins && goes_on && braces.statements() && loud(t) && begins_line(t) && std::string_view(code).substr(t.to, next.from - t.to).contains('\n');
    braces.take(t, t.kind == 'w' ? view(t) : std::string_view());
    if (alone) {
      found.push_back(t);
      braces.end();
    }
    t = next;
  }
  for (const auto& m : found) {  // in a blank behind it or before it, or in its own place: every place stays where it was
    const auto space = code.find_first_not_of("\r\n", m.to);
    if (space != npos && (code[space] == ' ' || code[space] == '\t')) {
      code[space] = ';';
    } else if (m.from > 0 && (code[m.from - 1] == ' ' || code[m.from - 1] == '\t')) {
      code.replace(m.from - 1, m.to - m.from + 1, code.substr(m.from, m.to - m.from) + ";");
    } else {
      code.replace(m.from, m.to - m.from, ";" + std::string(m.to - m.from - 1, ' '));
    }
  }
}

// Is this T::*, n::T<int>::*?
bool pointer_to_member(Tokens in) {
  for (Token t = in.next(); t.kind == 'w'; t = in.next()) {
    t = in.next();
    if (t.kind == '<') {
      for (int depth = 1; depth > 0; depth += t.kind == '<' ? 1 : t.kind == '>' ? -1 : 0) {
        t = in.next();
        if (t.kind == 0 || t.kind == ';' || t.kind == '{') return false;
      }
      t = in.next();
    }
    if (t.kind != 'q') return false;
    const auto at = in.at();
    if (in.next().kind == '*') return true;
    in.go(at);
  }
  return false;
}

// int __cdecl f(int a);: the parser knows these words before the body of a function only, and nobody asks for them. Before a T::* it is the
// word that tells it of a type.
void blank_conventions(std::string& code) {
  static const WordSet kConventions = {"__cdecl", "__stdcall", "__fastcall", "__thiscall", "__vectorcall", "__clrcall", "__pascal"};
  if (std::ranges::none_of(kConventions, [&](std::string_view w) { return code.contains(w); })) return;
  Tokens in(code);
  for (Token t = in.next(); t.kind != 0; t = in.next()) {
    if (t.kind != 'w' || !kConventions.contains(std::string_view(code).substr(t.from, t.to - t.from)) || pointer_to_member(in)) continue;
    code.replace(t.from, t.to - t.from, t.to - t.from, ' ');
  }
}

}  // namespace

void blank_declaration_macros(std::string& code, Instead& instead) {
  blank_conventions(code);
  plain_tries(code);
  end_statements(code);
  Heads(code, instead).read();
}

}  // namespace kk::analysis
