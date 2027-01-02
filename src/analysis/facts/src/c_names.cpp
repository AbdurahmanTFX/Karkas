#include "c_names.hpp"

#include <algorithm>
#include <cstddef>
#include <set>
#include <utility>
#include <vector>

#include "cpp_tokens.hpp"

namespace kk::analysis {

namespace {

// Words of C++, each with the signs that never stand behind it there: const char* class; f(new, 1); class->name. "A" is "->".
const std::map<std::string_view, std::string_view> kBehind = {
    {"class", "),;=.]}*+/%|&?!<>^-A"},  // not in template <class, class = int>
    {"typename", "),;=.]}*+/%|&?!<>^-A"},
    {"template", "),;=.]}*+/%|&?!>^-:A"},
    {"namespace", "),;=.]}*+/%|&?!<>^-:A"},
    {"new", "),;=.]}*+/%|&?!<>^-:[A"},
    {"delete", "),;=.]}/%|?<>^:A"},  // delete *p; and = delete;
    {"decltype", "),;=.]}*+/%|&?!<>^-:[A"},
    {"try", "),;=.]}*+/%|&?!<>^-[(A"},
    {"throw", "),=.]A"},
    {"operator", ");."},
    {"explicit", "),;=.]}*+/%|&?!<>^-:[A"},
    {"virtual", "),;=.]}+/%|?!<>^-:[A"},
    {"mutable", "),;=.]}*+/%|&?!<>^:"},  // [] mutable -> int
    {"using", "),;=.]}*+/%|&?!<>^-:[A"},
    {"concept", "),;=.]}*+/%|&?!<>^-:[A"},
    {"requires", "),;=.]}*/%|&?<>^:A"},
    {"compl", "),;=.]}A"},
    {"not", "),;=.]}A"},
};
const std::set<std::string_view> kTags = {"struct", "union", "enum"};

// Where the word stands, as a whole.
std::size_t word_in(std::string_view text, std::string_view word, std::size_t from = 0) {
  for (auto i = text.find(word, from); i != npos; i = text.find(word, i + 1)) {
    if ((i == 0 || !word_char(text[i - 1])) && (i + word.size() == text.size() || !word_char(text[i + word.size()]))) return i;
  }
  return npos;
}

}  // namespace

CNames::CNames(std::string& code) {
  struct Word {
    std::vector<std::size_t> names, others;  // where it stands: surely a name, or before a sign that C++ may have there too
    bool keyword = false;                    // somewhere it is surely the word of C++
  };
  const auto view = [&](const Token& t) { return std::string_view(code).substr(t.from, t.to - t.from); };
  std::map<std::string_view, Word> found;
  std::vector<char> open;  // the brackets; "<" of a list of template parameters only
  Token before, last, t;   // the one before the last
  Tokens in(code);
  const auto arrow = [&](const Token& a) { return a.kind == '-' && code.compare(a.from, 2, "->") == 0; };
  for (t = in.next(); t.kind != 0; before = last, last = t, t = in.next()) {
    switch (t.kind) {
      case '(':
      case '[':
      case '{': open.push_back(t.kind); break;
      case ')':
      case ']':
      case '}':
        while (!open.empty() && open.back() == '<') open.pop_back();
        if (!open.empty()) open.pop_back();
        break;
      case ';':  // it was no list: template < 5;
        while (!open.empty() && open.back() == '<') open.pop_back();
        break;
      case '<':
        if (last.kind == ']' || (last.kind == 'w' && view(last) == "template") || (!open.empty() && open.back() == '<')) open.push_back('<');
        break;
      case '>':
        if (!open.empty() && open.back() == '<' && last.kind != '-') open.pop_back();
        break;
      case 'w': {
        const auto word = view(t);
        const auto rule = kBehind.find(word);
        if (rule == kBehind.end()) break;
        const auto said = last.kind == 'w' ? view(last) : std::string_view();
        auto& w = found[rule->first];
        if (said == "operator" || (!open.empty() && open.back() == '<')) {
          w.keyword = true;
          break;
        }
        const Token next = Tokens(in).next();
        const bool points = last.kind == '>' && arrow(before) && before.to == last.from && !(word == "decltype" && next.kind == '(');  // s->new(1), but f() -> decltype(x)
        const bool member = points || (last.kind == '.' && before.kind != '.');
        const bool tag = kTags.contains(said) && !(said == "enum" && word == "class");                                                  // struct class {, but enum class Color {
        const bool begins = next.kind == 'w' || next.kind == 'n' || next.kind == 's' || next.kind == 'q' || next.kind == '{';
        const bool attribute = next.kind == '[' && code.compare(next.from, 2, "[[") == 0;
        const bool deleted = word == "delete" && last.kind == '=' && next.kind == ';';
        if (word != "operator" && (tag || (member && !begins))) w.names.push_back(t.from);
        else if (begins || attribute) w.keyword = true;
        else (!deleted && rule->second.contains(arrow(next) ? 'A' : next.kind) ? w.names : w.others).push_back(t.from);
        break;
      }
      default: break;
    }
  }
  std::erase_if(found, [](const auto& f) { return f.second.names.empty(); });
  if (found.empty()) return;
  for (const auto& [word, w] : found) {
    std::string as;
    for (const char c : std::string_view("_0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ")) {
      as = std::string(word.substr(0, word.size() - 1)) + c;
      if (word_in(code, as) == npos) break;
    }
    for (const auto at : w.names) code.replace(at, word.size(), as);
    if (!w.keyword) {
      for (const auto at : w.others) code.replace(at, word.size(), as);
    }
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
