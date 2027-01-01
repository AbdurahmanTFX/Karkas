#include "branch_code.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <set>
#include <utility>

#include "kk/base/text.hpp"

namespace kk::analysis {

namespace {

const std::set<std::string_view> kSteps = {"if", "else", "for", "while", "do", "switch", "case", "default", "try", "catch", "return"};
const std::set<std::string_view> kTypes = {"class", "struct", "union", "enum"};

// Goes through the code with its tokens: which of the open braces are of a namespace or of extern "C".
class Places {
 public:
  void take(const Token& t, std::string_view word) {
    if (t.kind == '{') open_.push_back(named_ || (last_ == 's' && linkage_));
    if (t.kind == '}' && !open_.empty()) open_.pop_back();
    if (t.kind == '{' || t.kind == '}' || t.kind == ';' || t.kind == '=') named_ = linkage_ = false;
    if (t.kind == 'w' && word == "namespace") named_ = true;
    if (t.kind == 'w') linkage_ = word == "extern";
    last_ = t.kind;
  }
  [[nodiscard]] bool only_places() const { return std::ranges::all_of(open_, [](bool x) { return x; }); }

 private:
  std::vector<bool> open_;
  bool named_ = false, linkage_ = false;  // the statement says so
  char last_ = 0;
};

void brace(Step& s, int depth, int low) {
  s.low = std::min(s.low, s.depth + low);
  s.depth += depth;
}

// The blanks before the first thing in the line of `at`.
std::int16_t indent(std::string_view code, std::size_t at) {
  const auto line = at == 0 ? 0 : code.rfind('\n', at - 1) + 1;
  int out = 0;
  for (auto i = line; i < at; ++i) {
    if (code[i] == '\t') out += 8 - out % 8;
    else if (code[i] == ' ') ++out;
    else break;
  }
  return static_cast<std::int16_t>(std::min(out, 30000));
}

bool first_in_line(std::string_view code, std::size_t at) {
  const auto line = at == 0 ? 0 : code.rfind('\n', at - 1) + 1;
  return code.substr(line, at - line).find_first_not_of(" \t") == npos;
}

}  // namespace

BranchCode::BranchCode(std::string_view text) : code(text) {
  read();
  const auto asks = [](const Group& g) { return g.open && !g.language; };
  if (std::ranges::none_of(groups, asks)) return;
  macro_places();
  std::set<int> places;  // the names that namespaces hang on
  const auto each_name = [](const Group& g, const auto& then) {
    for (const auto& b : g.branches) {
      for (const auto& s : b.taken) std::ranges::for_each(s, [&](const auto& n) { then(n.first); });
    }
  };
  for (const auto& g : groups) {
    if (asks(g) && std::ranges::any_of(g.branches, &Branch::place)) each_name(g, [&](int n) { places.insert(n); });
  }
  for (auto& g : groups) {
    if (!g.open) each_name(g, [&](int n) { g.holds_open = g.holds_open || places.contains(n); });
  }
  for (auto i = groups.size(); i-- > 0;) {
    if ((asks(groups[i]) || groups[i].holds_open) && groups[i].around != npos && !groups[groups[i].around].open) groups[groups[i].around].holds_open = true;
  }
  write_events();
}

void BranchCode::read() {
  Tokens in(code);
  std::vector<std::size_t> around;
  for (Token t = in.next(true); t.kind != 0; t = in.next(true)) {
    if ((t.kind == '{' || t.kind == '}') && !around.empty()) {
      auto& steps = groups[around.back()].branches.back().steps;
      if (steps.empty() || steps.back().group != npos) steps.emplace_back();
      const int n = t.kind == '{' ? 1 : -1;
      brace(steps.back(), n, n);
    }
    if (t.kind != '#') continue;
    const auto line = base::trim(code.substr(t.from + 1, t.to - t.from - 1));
    const auto word = line.substr(0, static_cast<std::size_t>(std::ranges::find_if_not(line, word_char) - line.begin()));
    const auto rest = line.substr(word.size());
    if (word == "if" || word == "ifdef" || word == "ifndef") {
      auto& g = groups.emplace_back();
      const auto at = groups.size() - 1;
      if (!around.empty()) {
        auto& outer = groups[around.back()];
        g.around = around.back();
        g.in = outer.branches.size() - 1;
        outer.branches.back().inner.push_back(at);
      }
      around.push_back(at);
      g.branches.push_back({.when = names.read(word, rest), .line = t.from, .from = t.to});
      lines_.push_back({t.from, at, 0, false});
    } else if (!around.empty() && (word.starts_with("el") || word == "endif")) {
      auto& g = groups[around.back()];
      g.branches.back().to = t.from;
      if (word == "endif") {
        lines_.push_back({t.from, around.back(), g.branches.size(), true});
        end(g, t);
        around.pop_back();
        if (!around.empty() && g.open) groups[around.back()].branches.back().steps.push_back({.group = static_cast<std::size_t>(&g - groups.data())});
      } else {
        g.branches.push_back({.when = word == "else" ? Condition{{{}}, {}} : names.read(word, rest), .line = t.from, .from = t.to});
        lines_.push_back({t.from, around.back(), g.branches.size() - 1, false});
      }
    }
  }
  if (!around.empty()) groups.clear();  // an #if without an end
  languages();
}

// The braces a branch leaves open, where the #ifs in it go together: by the first branches that do, or by those that leave none open.
Step BranchCode::weight(const Branch& b, Truth& truth, bool even) const {
  Step out;
  for (const auto& s : b.steps) {
    if (s.group == npos) {
      brace(out, s.depth, s.low);
      continue;
    }
    const Branch* taken = nullptr;
    const Setting* with = nullptr;
    for (const auto& x : groups[s.group].branches) {
      const auto can = std::ranges::find_if(x.taken, [&](const Setting& how) { return fits(how, truth); });
      if (can == x.taken.end() || (taken != nullptr && (!even || taken->depth == 0 || x.depth != 0))) continue;
      taken = &x;
      with = &*can;
    }
    if (taken == nullptr) continue;
    set(*with, truth);
    const auto inner = weight(*taken, truth, even);
    brace(out, inner.depth, inner.low);
  }
  return out;
}

void BranchCode::weigh(Branch& b) const {
  for (const bool even : {false, true}) {
    Truth truth(names.count(), -1);
    if (!b.taken.empty()) set(b.taken.front(), truth);
    const auto is = weight(b, truth, even);
    if (even && (is.depth != 0 || is.low < 0)) return;
    b.depth = is.depth;
    b.low = is.low;
    if (b.depth == 0 && b.low == 0) return;
  }
}

void BranchCode::end(Group& g, const Token& t) {
  g.end = t.to;
  const bool no_else = !g.branches.back().when.fails.empty() || g.branches.back().when.holds != Settings{{}} || g.branches.size() == 1;
  if (no_else) g.branches.push_back({.when = {{{}}, {}}, .line = t.from, .from = t.from, .to = t.from});  // none of them
  Settings before{{}};
  for (auto& b : g.branches) {
    b.taken = both(before, b.when.holds);
    before = both(before, b.when.fails);
    weigh(b);
  }
  g.open = std::ranges::any_of(g.branches, [](const Branch& b) { return b.depth != 0 || b.low < 0; });
  if (!g.open) return;
  for (auto& b : g.branches) {
    const auto all = kinds(b);
    b.empty = all.empty();
    b.closes_only = !b.empty && all.find_first_not_of('}') == std::string::npos;
    look_at_open(b);
  }
  const auto& first = g.branches.front();
  g.one_of = no_else && g.branches.size() > 2 && std::all_of(g.branches.begin(), std::prev(g.branches.end()), [&](const Branch& b) { return b.depth == first.depth && b.low == first.low; });
  g.border = g.branches.size() == 2 && g.branches[1].empty && (first.only_place || first.closes_only);
}

// A header for both languages has extern "C" in #ifdef __cplusplus and its end in another: without them it is the same code.
void BranchCode::languages() {
  const auto name = names.known("__cplusplus");
  if (!name) return;
  const auto of_c = [&](const Group& g) { return g.open && g.branches.front().when.holds == Settings{{{*name, true}}}; };
  int begun = 0;
  for (const auto& g : groups) {
    if (!of_c(g)) continue;
    const auto& first = g.branches.front();
    if (!g.border || (first.place && kinds(first) != "ws{")) return;  // a namespace
    begun += first.place ? 1 : -static_cast<int>(kinds(first).size());
  }
  if (begun != 0) return;
  for (auto& g : groups) g.language = of_c(g);
}

void BranchCode::macro_places() {
  for (auto& g : groups) {
    for (auto& b : g.branches) {
      if (!b.place) continue;
      Tokens in(code.substr(0, b.to));
      in.go(b.from);
      bool named = false;  // the word before was namespace
      for (Token t = in.next(); t.kind != 0 && !b.macro_place; t = in.next()) {
        const auto word = code.substr(t.from, t.to - t.from);
        b.macro_place = named && t.kind == 'w' && names.known(word).has_value();
        named = word == "namespace";
      }
    }
  }
}

// The kinds of its words and signs.
std::string BranchCode::kinds(const Branch& b) const {
  std::string out;
  Tokens in(code.substr(0, b.to));
  in.go(b.from);
  for (Token t = in.next(); t.kind != 0; t = in.next()) out += t.kind;
  return out;
}

// Of the #ifs in it all but the first branch: its depth goes by that one.
void BranchCode::other_branches(const Branch& b, std::vector<std::pair<std::size_t, std::size_t>>& out) const {
  for (const auto i : b.inner) {
    const auto& g = groups[i];
    other_branches(g.branches.front(), out);
    if (g.branches.size() > 1) out.emplace_back(g.branches[1].line, g.end);
  }
}

// What the braces belong to that it leaves open.
void BranchCode::look_at_open(Branch& b) const {
  Places places;
  std::vector<std::string> heads;
  std::string name, words;  // what stands before the "(" of the statement, all of it
  bool more = false, step = false, base = false;
  int inside = 0;
  Tokens in(code.substr(0, b.to));
  in.go(b.from);
  std::vector<std::pair<std::size_t, std::size_t>> others;
  other_branches(b, others);
  auto other = others.begin();
  for (Token t = in.next(); t.kind != 0; t = in.next()) {
    while (other != others.end() && other->second <= t.from) ++other;
    if (other != others.end() && other->first <= t.from) {
      in.go(other->second);
      continue;
    }
    const auto word = code.substr(t.from, t.to - t.from);
    places.take(t, word);
    if (t.kind == '(' && inside++ == 0 && name.empty()) name = words;
    if (t.kind == ')') --inside;
    if (t.kind == '{') heads.push_back(step ? std::string() : name.empty() ? words : name.substr(name.rfind(' ') + 1));
    if (t.kind == '}' && !heads.empty()) heads.pop_back();
    more = more || inside > 0 || t.kind == ';' || (t.kind == '}' && !heads.empty());
    if (t.kind == '{' || t.kind == '}' || t.kind == ';') {
      name.clear();
      words.clear();
      step = base = false;
      inside = 0;
    } else if (inside == 0 && t.kind != ')') {
      step = step || kSteps.contains(word);
      base = base || t.kind == ':';  // class Ring : public Base
      if (!base) words += (words.empty() ? "" : " ") + std::string(word);
    }
  }
  b.place = b.low == 0 && b.depth > 0 && places.only_places();
  b.only_place = b.place && !more && words.empty() && static_cast<int>(heads.size()) == b.depth;
  if (!b.place && b.low == 0 && !heads.empty()) b.head = heads.front();
}

void BranchCode::write_events() {
  last_use.assign(names.count(), 0);
  Tokens in(code);
  Statement now;
  std::vector<Statement> before;  // at each of the #ifs around
  int inside = 0;                 // "("
  int words = 0;                  // since the last of them
  Token last;
  bool linkage = false;  // the last word was extern
  bool generic = false;  // it begins with template
  auto line = lines_.begin();
  const auto fresh = [&] {
    now = {};
    inside = words = 0;
    linkage = false;
  };
  const auto add = [&](Event::Kind kind, std::size_t group = 0, std::size_t branch = 0) -> Event& {
    auto& e = events.emplace_back();
    e.kind = kind;
    e.group = static_cast<std::uint32_t>(group);
    e.branch = static_cast<std::uint32_t>(branch);
    return e;
  };
  const auto asks = [&](const Group& g) {
    for (const auto& b : g.branches) {
      for (const auto& s : b.taken) {
        for (const auto& [name, is] : s) last_use[static_cast<std::size_t>(name)] = events.size();
      }
    }
  };
  for (Token t = in.next(true); t.kind != 0; t = in.next(true)) {
    if (t.kind == '#') {
      if (line == lines_.end() || line->from != t.from) continue;
      const auto [from, at, branch, end] = *line++;
      auto& g = groups[at];
      if (g.language) {
        while (line != lines_.end() && line->from < g.end) ++line;
        in.go(g.end);
        continue;
      }
      if (g.holds_open) {
        if (branch > 0) add(Event::Kind::Leave, at, branch - 1);
        if (branch == 0) g.at = events.size();
        asks(g);
        if (!end) add(Event::Kind::Enter, at, branch);
        else g.after = events.size();
      }
      if (!g.open) continue;
      if (branch == 0) {
        g.at = events.size();
        asks(g);
        add(Event::Kind::If, at);
        before.push_back(now);
      } else {
        add(Event::Kind::Said).said = now;
        add(Event::Kind::Jump, at);
        now = before.back();
        inside = words = 0;
      }
      if (branch < g.branches.size()) g.branches[branch].entry = events.size();
      if (!end) continue;
      if (branch < g.branches.size()) {  // none of them
        add(Event::Kind::Said).said = now;
        add(Event::Kind::Jump, at);
      }
      g.after = events.size();
      before.pop_back();
      fresh();
      now.joined = true;
      continue;
    }
    if (!events.empty() && events.back().kind == Event::Kind::Close && events.back().to == last.to && t.kind != '}' &&
        code.substr(last.to, t.from - last.to).find('\n') == npos) {
      events.back().goes_on = true;
    }
    const auto word = code.substr(t.from, t.to - t.from);
    if (now.from == npos) {
      now.from = t.from;
      now.indent = indent(code, t.from);
      generic = false;
    }
    generic = generic || (word == "template" && inside == 0);
    if (t.kind == 'w') {
      if (last.kind == ')' && inside == 0 && now.call && !now.step && last.from > now.from) now.old_head = true;
      if (inside == 0) {
        ++words;
        if (kTypes.contains(word)) {
          now.type = true;
          now.value = false;  // template <class T = int> class Ring {
        }
      }
      now.step = now.step || kSteps.contains(word);
      now.named = now.named || word == "namespace";
      linkage = word == "extern";
      now.linked = false;
    } else if (t.kind == '(') {
      static const std::set<std::string_view> kSaid = {"alignas", "__attribute__", "__declspec"};
      if (inside++ == 0) {
        now.words = static_cast<std::uint8_t>(std::clamp<int>(words, now.words, 9));
        words = 0;
        now.type = now.type && last.kind == 'w' && kSaid.contains(code.substr(last.from, last.to - last.from));
        now.value = now.value && !generic;  // template <int N = 4> int f(
      }
      now.call = true;
    } else if (t.kind == ')') {
      --inside;
    } else if (t.kind == '=') {
      now.value = now.value || inside == 0;
      now.named = false;
    } else if (t.kind == '[') {
      now.lambda = true;
    } else if (t.kind == 's') {
      now.linked = linkage && last.kind == 'w';
    } else if (t.kind == '{' || t.kind == '}' || (t.kind == ';' && (inside == 0 || !now.step))) {  // for (;;)
      auto& e = add(t.kind == '{' ? Event::Kind::Open : t.kind == '}' ? Event::Kind::Close : Event::Kind::Stop);
      e.from = t.from;
      e.to = t.to;
      e.leads = t.kind == '}' && first_in_line(code, t.from);
      e.indent = t.kind == ';' ? std::int16_t{0} : indent(code, t.from);
      if (inside > 0) now.lambda = true;  // a block in the brackets of a call
      e.in_call = t.kind == ';' && inside > 0;
      e.said = now;
      const int still = e.in_call ? inside : 0;
      fresh();
      inside = still;
    }
    last = t;
  }
}

}  // namespace kk::analysis
