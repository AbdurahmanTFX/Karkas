#include "c_names.hpp"

#include <algorithm>
#include <cstddef>
#include <set>
#include <utility>
#include <vector>

#include "cpp_tokens.hpp"
#include "kk/base/text.hpp"

namespace kk::analysis {

namespace {

// Words of C++, each with the signs that stand behind it only where it is a name: const char* class; f(new, 1); class->name. "A" is "->".
const std::map<std::string_view, std::string_view> kBehind = {
    {"class", "),;=.]}*+/%|&?!<>^-[A"},
    {"typename", "),;=.]}*+/%|&?!<>^-[A"},
    {"template", "),;=.]}*+/%|&?!>^-:[A"},
    {"namespace", "),;=.]}*+/%|&?!<>^-:[A"},
    {"new", "),;=.]}*+/%|&?!<>^-:[A"},
    {"delete", "),;=.]}/%|?<>^:A"},  // delete *p;
    {"decltype", "),;=.]}*+/%|&?!<>^-:[A"},
    {"try", "),;=.]}*+/%|&?!<>^-[A"},
    {"throw", "),=.]A"},
    {"operator", ");."},
    {"explicit", "),;=.]}*+/%|&?!<>^-:[A"},
    {"virtual", "),;=.]}*+/%|&?!<>^-:[A"},
    {"mutable", "),;=.]}*+/%|&?!<>^:"},  // [] mutable -> int
    {"using", "),;=.]}*+/%|&?!<>^-:[A"},
    {"concept", "),;=.]}*+/%|&?!<>^-:[A"},
    {"requires", "),;=.]}*/%|&?<>^:A"},
    {"compl", "),;=.]}A"},
    {"not", "),;=.]}A"},
};

using Words = std::set<std::string_view>;
const Words kTags = {"struct", "union", "enum"};

// They say how, not of what type: what follows them is no name yet.
const Words kHow = {"static", "inline", "const", "constexpr", "consteval", "constinit", "extern", "volatile", "register", "thread_local", "typedef"};
const Words kSigns = {"and", "or", "xor", "bitand", "bitor", "not", "compl", "co_return", "co_await", "co_yield"};
const Words kAssembler = {"asm", "__asm__", "__asm"};

// Reads the code once: where such words stand, and whether it is C++ after all. `c`: it is C for sure.
class Reader {
 public:
  Reader(std::string_view code, bool c) : code_(code), in_(code), c_(c) {}

  struct Word {
    std::vector<std::size_t> at;
    bool name = false;  // somewhere it is surely one
  };
  std::map<std::string_view, Word> words;

  // False where the code is C++: then each of these words is its own.
  bool read() {
    for (Token t = in_.next(true); t.kind != 0; t = in_.next(true)) {
      if (t.kind == '#') {
        line(base::trim(view(t).substr(1)));
        continue;
      }
      if (!for_cpp()) {
        if (t.kind == 'q' && !c_ && assembler_ == 0 && !attribute_) return false;
        if (t.kind == 'w' && word(t) && !c_) return false;
      }
      if (t.kind == '(') {
        ++depth_;
        if (assembler_ == 0 && last_.kind == 'w' && (kAssembler.contains(view(last_)) || (view(last_).contains("volatile") && kAssembler.contains(view(before_))))) assembler_ = depth_;  // asm("" ::: "memory")
      }
      if (t.kind == ')' && depth_ > 0 && depth_-- == assembler_) assembler_ = 0;
      if (t.kind == '[' && last_.kind == '[') attribute_ = true;  // [[gnu::packed]] is C too
      if (t.kind == ']') attribute_ = false;
      before_ = last_;
      last_ = t;
    }
    return true;
  }

 private:
  [[nodiscard]] std::string_view view(const Token& t) const { return code_.substr(t.from, t.to - t.from); }
  [[nodiscard]] bool arrow(const Token& t) const { return t.kind == '-' && code_.substr(t.from).starts_with("->"); }

  // #ifdef __cplusplus: what stands in it is not for C.
  void line(std::string_view said) {
    if (said.starts_with("if")) {
      const auto at = said.find("__cplusplus");
      const auto before = base::trim(said.substr(0, std::min(at, said.size())));
      const bool asks = at != npos, no = said.starts_with("ifndef") || before.ends_with("!") || before.ends_with("!defined") || before.ends_with("!defined(");
      branches_.push_back({asks && !no, asks && no});
    } else if (said.starts_with("el") && !branches_.empty()) {
      branches_.back() = {branches_.back().second, false};
    } else if (said.starts_with("endif") && !branches_.empty()) {
      branches_.pop_back();
    }
  }
  [[nodiscard]] bool for_cpp() const { return std::ranges::any_of(branches_, &std::pair<bool, bool>::first); }

  // Says whether only C++ has the word in such a place.
  bool word(const Token& t) {
    const auto w = view(t);
    const auto said = last_.kind == 'w' ? view(last_) : std::string_view();
    Tokens ahead = in_;
    const Token next = ahead.next();
    const bool member = (last_.kind == '.' && before_.kind != '.') || (last_.kind == '>' && arrow(before_) && before_.to == last_.from);  // s->new(1)
    if (!member && is_cpp(w, said, next, ahead)) return true;
    const auto rule = kBehind.find(w);
    if (rule == kBehind.end()) return false;
    auto& found = words[rule->first];
    found.at.push_back(t.from);
    const auto tells = [](std::string_view x) { return !is_statement(x) && !kHow.contains(x) && !kSigns.contains(x); };
    const bool type = (last_.kind == 'w' && tells(said)) || (last_.kind == '*' && before_.kind == 'w' && tells(view(before_)));
    found.name = found.name || member || kTags.contains(said) || rule->second.contains(arrow(next) ? 'A' : next.kind) || (type && next.kind == '(');  // int new(int a)
    return false;
  }

  [[nodiscard]] static bool is_statement(std::string_view w) { return w == "return" || w == "else" || w == "do" || w == "case" || w == "goto" || w == "sizeof"; }

  bool is_cpp(std::string_view w, std::string_view said, const Token& next, Tokens ahead) const {
    const auto one_of = [](char c, std::string_view of) { return of.contains(c); };
    const bool begins = last_.kind == 0 || one_of(last_.kind, ";{}:>)");
    const bool named = next.kind == 'w' || next.kind == 'q';
    if (w == "template") return next.kind == '<' && depth_ == 0 && (begins || last_.kind == 'w') && !is_statement(said);  // but for (; template < 5;)
    if (w == "class") return next.kind == 'w' && (begins || said == "friend" || said == "enum" || said == "typedef" || said == "export");
    if (w == "namespace") return (named || next.kind == '{') && (begins || said == "using" || said == "inline" || said == "export");
    if (w == "public" || w == "private" || w == "protected") return next.kind == ':' && begins;
    if (w == "static_cast" || w == "const_cast" || w == "reinterpret_cast" || w == "dynamic_cast") return next.kind == '<';
    if (w == "operator" && next.kind == 'w') return !kTags.contains(said);
    if (w == "operator") return is_operator(next, ahead) && (last_.kind == 'w' || last_.kind == 'q' || one_of(last_.kind, "&*>]")) && !is_statement(said) && !kTags.contains(said);
    if (w == "typename") return named && last_.kind != '*' && last_.kind != 'w';
    if (w == "using" || w == "explicit" || w == "virtual" || w == "mutable" || w == "concept") return (named || next.kind == '~') && (begins || said == "constexpr" || said == "inline");
    if (w == "try") return next.kind == '{' && begins;
    if (w == "catch") return next.kind == '(' && last_.kind == '}';
    if (w == "throw") return (begins && (named || one_of(next.kind, "ns;"))) || (last_.kind == ')' && next.kind == '(');
    if (w == "not" || w == "compl") return (named || next.kind == 'n') && (last_.kind != 'w' || is_statement(said) || kSigns.contains(said));
    if (w == "decltype") return next.kind == '(' && (last_.kind == 'w' ? kHow.contains(said) : last_.kind != '*');
    if (w == "new") {
      if (!one_of(last_.kind, "=(,{?:") && said != "return" && !kSigns.contains(said)) return false;
      for (int depth = next.kind == '(' ? 1 : 0; depth > 0;) {  // new (place) T
        const Token t = ahead.next();
        if (t.kind == 0 || t.kind == ';') return false;
        depth += t.kind == '(' ? 1 : t.kind == ')' ? -1 : 0;
      }
      return named || (next.kind == '(' && ahead.next().kind == 'w');
    }
    if (w == "delete") {
      if (next.kind == '[') return ahead.next().kind == ']';
      return (begins && (named || next.kind == '*' || next.kind == '&')) || (before_.kind == ')' && last_.kind == '=');
    }
    return false;
  }

  // operator bool, operator==(, operator()(
  static bool is_operator(const Token& next, Tokens ahead) {
    if (next.kind == 'w' || next.kind == 's') return true;
    Token t = ahead.next();
    if (next.kind == '(' || next.kind == '[') return t.kind == (next.kind == '(' ? ')' : ']') && ahead.next().kind == '(';
    for (int i = 0; i < 2 && std::string_view("=<>&|+-*").contains(t.kind) && t.kind != 0; ++i) t = ahead.next();
    return t.kind == '(' && next.kind != ')' && next.kind != ';' && next.kind != ',' && next.kind != '.';
  }

  std::string_view code_;
  Tokens in_;
  bool c_;
  Token before_, last_;                          // the two before the one that is read
  int depth_ = 0;                                // in so many "("
  int assembler_ = 0;                            // the "(" of asm(...) that is open
  bool attribute_ = false;                       // in [[...]]
  std::vector<std::pair<bool, bool>> branches_;  // of each open #if: this branch is for C++, the next one is
};

// Where the word stands, as a whole.
std::size_t word_in(std::string_view text, std::string_view word, std::size_t from = 0) {
  for (auto i = text.find(word, from); i != npos; i = text.find(word, i + 1)) {
    if ((i == 0 || !word_char(text[i - 1])) && (i + word.size() == text.size() || !word_char(text[i + word.size()]))) return i;
  }
  return npos;
}

}  // namespace

CNames::CNames(std::string& code, std::string_view file) {
  const auto dot = file.rfind('.');
  const auto kind = dot == npos ? std::string() : base::to_lower(file.substr(dot + 1));
  static const Words kCpp = {"cc", "cpp", "cxx", "c++", "hpp", "hh", "hxx", "h++", "ipp", "tpp", "tcc", "ixx", "cppm", "mm", "cu"};
  if (kCpp.contains(kind) || file.ends_with(".C")) return;
  Reader in(code, kind == "c");
  if (!in.read()) return;
  for (const auto& [word, found] : in.words) {
    if (!found.name) continue;
    std::string as;
    for (const char c : std::string_view("_0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ")) {
      as = std::string(word.substr(0, word.size() - 1)) + c;
      if (word_in(code, as) == npos) break;
    }
    for (const auto at : found.at) code.replace(at, word.size(), as);
    was_.emplace(std::move(as), word);
  }
}

void CNames::restore(std::string& text) const {
  for (const auto& [as, word] : was_) {
    for (auto i = word_in(text, as); i != npos; i = word_in(text, as, i + as.size())) text.replace(i, as.size(), word);
  }
}

FileFacts CNames::restored(FileFacts facts) const {
  if (was_.empty()) return facts;
  for (auto& s : facts.symbols) {
    for (auto* text : {&s.name, &s.scope, &s.signature}) restore(*text);
  }
  for (auto& r : facts.refs) {
    for (auto* text : {&r.target, &r.scope, &r.on}) {
      if (r.kind != "include") restore(*text);
    }
  }
  for (auto& d : facts.defs) {
    restore(d.name);
    for (auto* list : {&d.calls, &d.uses, &d.also, &d.writes}) {
      const bool sorted = std::ranges::is_sorted(*list);
      for (auto& text : *list) restore(text);
      if (sorted) std::ranges::sort(*list);
    }
  }
  return facts;
}

}  // namespace kk::analysis
