#include "branch_code.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <optional>
#include <ranges>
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

// The name of a function, of the words before its "(".
std::string function_name(const std::string& words) {
  const auto sign = words.rfind("operator ");
  return words.substr(sign != npos ? sign : words.rfind(' ') + 1);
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
    if (g.open) continue;
    each_name(g, [&](int n) { g.holds_open = g.holds_open || places.contains(n); });
    // #if !defined(A) || defined(B), and an #ifndef B in it: only without A.
    if (g.around != npos && groups[g.around].holds_open && groups[g.around].branches[g.in].there.size() > 1) g.holds_open = true;
  }
  for (auto i = groups.size(); i-- > 0;) {
    if ((asks(groups[i]) || groups[i].holds_open) && groups[i].around != npos && !groups[groups[i].around].open) groups[groups[i].around].holds_open = true;
  }
  write_events();
}

void BranchCode::read() {
  struct Said {  // since the statement or the branch begins
    bool step = false, type = false, call = false;  // if, for, ...; class, struct, ...; int f(
    bool first = false;                             // : a(1), behind a call
    bool head = false;                              // it ends in a call, or in a call and noexcept or a macro
    bool code = false;                              // more than macros: LIB_END, LIB_DECLARE(x)
    int inside = 0, words = 0;                      // "(", and words outside of them
    char last = 0;
    // It is not over. A macro alone may be all of it.
    [[nodiscard]] bool begun() const { return last != 0 && std::string_view(";{}:").find(last) == npos && (code || step || inside > 0); }
    [[nodiscard]] bool code_behind() const { return step || last == ')' || (!type && (head || call)); }  // what the "{" that comes here opens
    // The "{" that comes here ends no statement: it is of a value, or of a type.
    [[nodiscard]] bool goes_on() const {
      if (inside > 0 || (type && !call && last != '=')) return true;
      return std::string_view("=,(").find(last) != npos ? last != 0 : first && (last == 'w' || last == '>');
    }
  };
  struct Ended {
    std::size_t group;
    bool behind = false;  // something stands between its #endif and here
    bool goes_on = false;  // and that is no beginning: const, or : a(1)
  };
  struct Around {
    std::size_t group;
    Said said;
    std::vector<Ended> ended;
    Settings settings;  // that lead to it
    std::vector<Said> open, open_behind;  // what stands before each "{" around it; the same at the end of its first branch
    bool cuts = false;  // it stands in the brackets of a statement, or one of its branches begins with else or ends in while (x)
    int inside = 0;     // at the end of its first branch
  };
  Tokens in(code);
  std::vector<Around> around;
  Said now;
  std::vector<Said> open;    // what stands before each "{"
  std::vector<Ended> ended;  // the #ifs that are over and the statement is not
  const auto opens = [&](Group& g) {  // its braces close, but it cuts a statement in two: the parser may not follow
    g.open = true;
    look_at(g);
  };
  bool begins = false;       // a branch
  const auto macro = [](std::string_view word) { return std::ranges::none_of(word, [](unsigned char c) { return std::islower(c) != 0; }); };
  for (Token t = in.next(true); t.kind != 0; t = in.next(true)) {
    if (t.kind != '#') {
      if (std::exchange(begins, false)) {  // a branch: with what goes on with a statement?
        static const std::set<std::string_view> kGoOn = {"const", "volatile", "noexcept", "override", "final", "throw", "requires"};
        auto& here = around.back();
        const auto word = code.substr(t.from, t.to - t.from);
        const bool head = here.said.head && std::ranges::none_of(open, &Said::code_behind);  // BOOL CRC(BYTE B), RGB()
        here.cuts = here.cuts || word == "else" || t.kind == ',' || (head && std::string_view("{:=").find(t.kind) != npos) ||
                    (here.said.begun() && (std::string_view("{:=?.)]&|<").find(t.kind) != npos || kGoOn.contains(word)));
      }
      if (t.kind == '{' || t.kind == '}' || (t.kind == ';' && (now.inside == 0 || !now.step))) {  // for (;;)
        for (const auto& x : ended) {
          auto& g = groups[x.group];
          if (t.kind != '{' || now.inside > 0 || now.step || g.open) continue;
          const auto its = [&](const Branch& b) { return x.behind ? b.heads && (x.goes_on || b.waits) : b.unfinished && !b.waits; };  // {1}, #endif {2} is a list
          if (std::ranges::any_of(g.branches, its)) opens(g);
        }
        ended.clear();
        if (t.kind == '{') open.push_back(now);
        now = {.last = t.kind};
        if (t.kind == '}' && !open.empty()) {
          if (open.back().goes_on()) now = open.back(), now.last = 'v';
          open.pop_back();
        }
        if (t.kind == ';' || around.empty()) continue;
        auto& steps = groups[around.back().group].branches.back().steps;
        if (steps.empty() || steps.back().group != npos) steps.emplace_back();
        const int n = t.kind == '{' ? 1 : -1;
        brace(steps.back(), n, n);
        continue;
      }
      const auto word = code.substr(t.from, t.to - t.from);
      for (auto i = ended.size(); i-- > 0 && !ended[i].behind;) {
        static const std::set<std::string_view> kBehind = {":", "&", "const", "volatile", "noexcept", "override", "final", "throw", "requires"};
        ended[i].behind = true;
        if (word == "else" && !groups[ended[i].group].open) opens(groups[ended[i].group]);
        ended[i].goes_on = kBehind.contains(word) || code.substr(t.from).starts_with("->");
      }
      now.last = t.kind;
      now.code = now.code || (now.inside == 0 && t.kind != '(' && t.kind != ')' && !(t.kind == 'w' && macro(word)));
      now.first = now.first || (t.kind == ':' && (now.call || (now.head && !now.step)) && now.inside == 0);
      now.head = now.inside == (t.kind == ')' ? 1 : 0) && (t.kind == ')' || (now.head && t.kind == 'w' && (word == "noexcept" || macro(word))));
      if (t.kind == '(') {
        now.call = now.call || (now.inside == 0 && now.words > 1);
        ++now.inside;
      } else if (t.kind == ')') {
        --now.inside;
      } else if (t.kind == 'w' && now.inside == 0) {
        ++now.words;
        now.step = now.step || kSteps.contains(word);
        now.type = now.type || kTypes.contains(word);
      }
      continue;
    }
    const auto line = base::trim(code.substr(t.from + 1, t.to - t.from - 1));
    const auto word = line.substr(0, static_cast<std::size_t>(std::ranges::find_if_not(line, word_char) - line.begin()));
    const auto rest = line.substr(word.size());
    if (word == "if" || word == "ifdef" || word == "ifndef") {
      auto& g = groups.emplace_back();
      const auto at = groups.size() - 1;
      if (!around.empty()) {
        auto& outer = groups[around.back().group];
        g.around = around.back().group;
        g.in = outer.branches.size() - 1;
        outer.branches.back().inner.push_back(at);
      }
      Settings settings{{}};
      if (!around.empty()) {
        constexpr std::size_t kLong = 64;  // names: of more only the last are looked at
        const auto& outer = groups[around.back().group].branches.back();
        settings = both(around.back().settings, outer.taken);
        if (settings.empty() || settings.front().size() > kLong) settings = outer.taken.empty() ? Settings{{}} : outer.taken;
      }
      around.push_back({at, now, std::move(ended), std::move(settings), open, {}, now.inside > 0});
      ended.clear();
      begin(g, names.read(word, rest), t);
      lines_.push_back({t.from, at, 0, false});
    } else if (!around.empty() && (word.starts_with("el") || word == "endif")) {
      auto& here = around.back();
      auto& g = groups[here.group];
      auto& b = g.branches.back();
      b.to = t.from;
      b.unfinished = now.last != 0 && std::string_view(";{}").find(now.last) == npos && !now.step && now.inside == 0 && here.said.inside == 0;
      b.heads = b.unfinished && (now.type || now.call);
      b.waits = now.last == ':' || now.last == ',';
      if (g.branches.size() == 1) here.inside = now.inside, here.open_behind = open;
      here.cuts = here.cuts || now.begun();
      std::ranges::copy(ended, std::back_inserter(here.ended));
      ended.clear();
      if (word == "endif") {
        lines_.push_back({t.from, here.group, g.branches.size(), true});
        end(g, t, here.settings);
        if (here.cuts && !g.open) opens(g);
        ended = std::move(here.ended);
        open = std::move(here.open_behind);
        ended.push_back({here.group});
        const auto last = now.last != 0 ? now.last : here.said.last;
        now = here.said;
        now.last = last;
        now.inside = here.inside;
        begins = false;
        const auto at = here.group;
        around.pop_back();
        if (!around.empty() && (g.open || g.uneven)) groups[around.back().group].branches.back().steps.push_back({.group = at});
        continue;
      }
      begin(g, word == "else" ? Condition{{{}}, {}} : names.read(word, rest), t);
      lines_.push_back({t.from, here.group, g.branches.size() - 1, false});
    } else {
      continue;
    }
    if (word.starts_with("el")) open = around.back().open;
    const auto& said = around.back().said;  // in a branch
    now = {.step = said.step, .first = said.first, .inside = said.inside};
    begins = true;
  }
  if (!around.empty()) groups.clear();  // an #if without an end
  languages();
}

void BranchCode::begin(Group& g, Condition when, const Token& t) {
  const auto before = g.branches.empty() ? Settings{{}} : g.branches.back().fails;
  auto& b = g.branches.emplace_back();
  b.taken = both(before, when.holds);
  b.fails = both(before, when.fails);
  b.when = std::move(when);
  b.line = t.from;
  b.from = t.to;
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
    if (left_ == 0) {  // as if it stood alone
      brace(out, groups[s.group].branches.front().depth, groups[s.group].branches.front().low);
      continue;
    }
    --left_;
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

// It closes all it opens, but not with every branch of the #ifs in it.
bool BranchCode::opens_with(const Branch& b, const Truth& here) const {
  constexpr std::size_t kMost = 32;
  std::vector<std::size_t> in;
  const auto add = [&](const Branch& x) {
    for (const auto& s : x.steps) {
      if (s.group != npos && in.size() < kMost) in.push_back(s.group);
    }
  };
  add(b);
  for (std::size_t i = 0; i < in.size(); ++i) {
    for (const auto& x : groups[in[i]].branches) {
      add(x);
      const auto can = std::ranges::find_if(x.taken, [&](const Setting& how) { return fits(how, here); });
      if (can == x.taken.end()) continue;
      auto truth = here;
      set(*can, truth);
      if (const auto is = weight(b, truth, false); is.depth != 0 || is.low < 0) return true;
    }
  }
  return false;
}

void BranchCode::weigh(Branch& b, Group& g, const Settings& around) const {
  constexpr std::size_t kTries = 6;
  const auto closed = [](const Step& s) { return s.depth == 0 && s.low == 0; };
  b.there = both(around, b.taken);
  if (b.there.empty()) b.there = b.taken;
  if (b.there.empty()) b.there.emplace_back();
  std::optional<Step> open;
  bool even = false;
  for (const auto& way : b.there | std::views::take(b.inner.empty() ? 1 : kTries)) {
    Truth here(names.count(), -1);
    set(way, here);
    const auto by = [&](bool all_closed) {
      auto truth = here;
      return weight(b, truth, all_closed);
    };
    const auto first = by(false);
    if (!closed(first) && !open) open = first;
    if (b.inner.empty()) break;
    even = even || closed(first) || closed(by(true));
    if (!open && opens_with(b, here)) open = Step{};
  }
  if (!open) return;
  if (even) g.uneven = true;
  else b.depth = open->depth, b.low = open->low;
}

void BranchCode::end(Group& g, const Token& t, const Settings& around) {
  g.end = t.to;
  const bool no_else = !g.branches.back().when.fails.empty() || g.branches.back().when.holds != Settings{{}} || g.branches.size() == 1;
  if (no_else) {  // none of them
    begin(g, {{{}}, {}}, t);
    g.branches.back().from = g.branches.back().to = t.from;
  }
  for (auto& b : g.branches) weigh(b, g, around);
  if (std::ranges::any_of(g.branches, [](const Branch& b) { return b.depth != 0 || b.low < 0; })) g.open = true;
  if (g.open || g.uneven) look_at(g);
}

void BranchCode::look_at(Group& g) const {
  const bool no_else = g.branches.back().from == g.branches.back().line;
  const bool heads = std::ranges::all_of(g.branches, [](const Branch& b) { return b.depth == 0 && b.low == 0; });  // the parser may follow only one of them
  for (auto& b : g.branches) {
    const auto all = braces(b);
    b.empty = all.empty() && !heads && !says(b);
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
    if (!g.border || (first.place && braces(first) != "ws{")) return;  // a namespace
    begun += first.place ? 1 : -static_cast<int>(braces(first).size());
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

// It has a #define or an #include.
bool BranchCode::says(const Branch& b) const {
  Tokens in(code.substr(0, b.to));
  in.go(b.from);
  for (Token t = in.next(true); t.kind == '#'; t = in.next(true)) {
    const auto word = base::trim(code.substr(t.from + 1, t.to - t.from - 1));
    if (word.starts_with("define") || word.starts_with("include")) return true;
  }
  return false;
}

// The kinds of its words and signs: all of them where it has nothing but "}", else the first few.
std::string BranchCode::braces(const Branch& b) const {
  constexpr std::size_t kFew = 4;
  std::string out;
  Tokens in(code.substr(0, b.to));
  in.go(b.from);
  bool only = true;
  for (Token t = in.next(); t.kind != 0 && (only || out.size() < kFew); t = in.next()) {
    out += t.kind;
    only = only && t.kind == '}';
  }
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
  std::string old;          // int f(a) int a; {: the parser follows the other head only, so the two are as functions with two names
  int behind = 0;           // words behind the ")"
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
    if (t.kind == '{') heads.push_back(step ? std::string() : !name.empty() ? function_name(name) : words.empty() ? old : words);
    if (t.kind == '{') old.clear();
    if (t.kind == ';' && heads.empty() && behind > 1 && !step) old = function_name(name) + " old";
    if (t.kind == '}' && !heads.empty()) heads.pop_back();
    more = more || inside > 0 || t.kind == ';' || (t.kind == '}' && !heads.empty());
    if (t.kind == '{' || t.kind == '}' || t.kind == ';') {
      name.clear();
      words.clear();
      step = base = false;
      inside = behind = 0;
    } else if (inside == 0 && t.kind != ')') {
      if (t.kind == 'w' && !name.empty()) ++behind;
      step = step || kSteps.contains(word);
      base = base || t.kind == ':';  // class Ring : public Base
      if (!base) words += (words.empty() ? "" : " ") + std::string(word);
    }
  }
  b.place = b.low == 0 && b.depth > 0 && places.only_places();
  b.only_place = b.place && !more && words.empty() && static_cast<int>(heads.size()) == b.depth;
  if (!b.place && b.low == 0 && !heads.empty()) b.head = heads.front();
  if (!b.place && heads.empty() && words.empty()) b.head = old;
  if (b.unfinished && heads.empty() && !name.empty()) b.head = function_name(name);
}

// What comes after the "}" `close`; `line`: the next of lines_. A branch ends with its #if.
Event::Then BranchCode::behind(const Token& close, std::size_t line) const {
  constexpr int kFar = 256;
  Tokens in(code);
  in.go(close.to);
  auto t = in.next(true);
  for (int lines = 0; t.kind == '#'; t = in.next(true)) {
    if (++lines > kFar) return Event::Then::Other;
    if (line == lines_.size() || lines_[line].from != t.from) continue;
    const auto& l = lines_[line++];
    const auto& g = groups[l.group];
    if (!g.language && (l.end || l.branch == 0)) continue;
    in.go(g.end);
    while (line < lines_.size() && lines_[line].from < g.end) ++line;
  }
  switch (t.kind) {
    case ';': return Event::Then::End;
    case 0: case '}': case 'q': case '~': case '@': return Event::Then::Other;
    case '[': return code.substr(t.to).starts_with('[') ? Event::Then::Other : Event::Then::Sign;
    case 'w': break;
    default: return Event::Then::Sign;
  }
  if (code.substr(t.from, t.to - t.from) == "catch") return Event::Then::Catch;
  return code.substr(close.to, t.from - close.to).find('\n') == npos ? Event::Then::Word : Event::Then::Below;
}

void BranchCode::write_events() {
  last_use.assign(names.count(), 0);
  Tokens in(code);
  Statement now;
  struct Before {
    Statement now;
    int inside;
    std::vector<int> open;
    int still = 0;  // in so many "(" behind its first branch
  };
  std::vector<Before> before;     // at each of the #ifs around
  std::vector<int> open;          // of each "{": in so many "("
  int inside = 0;                 // "("
  int words = 0;                  // since the last of them
  int typed = 0;                  // the last of them that is class, struct ...: in class LIB_ONLY(LIB_API) Ring { the next one is a macro
  Token last;
  bool linkage = false;  // the last word was extern
  bool generic = false;  // it begins with template
  bool based = false;    // class Ring : public LIB_BASE(1, 2)
  bool free = false;     // it may have a "," behind its brackets: -> std::pair<int, int>, or : a(1), b(2)
  bool named = false;    // operator<<
  bool tail = false;     // a word stands behind its last ")"
  auto line = lines_.begin();
  const auto fresh = [&] {
    now = {};
    inside = words = 0;
    linkage = based = free = named = tail = false;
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
  const auto sign = [&](const Token& t) {  // outside of every bracket
    const auto rest = code.substr(t.from);
    if (t.kind == ':' || rest.starts_with("->")) free = true;
    else if (t.kind == ',') now.sum = now.sum || (now.call && !free && !generic);
    else if (t.kind == '.') now.sum = now.sum || !(rest.starts_with("..") || code.substr(0, t.from).ends_with("."));
    else if (rest.starts_with("<<") && !named) now.sum = true;
    else if (std::string_view("?+-/%|^!").find(t.kind) != npos) now.sum = now.sum || !(generic || named);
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
        if (!end || branch < g.branches.size()) {
          add(Event::Kind::Enter, at, branch);
          g.branches[branch].entry = events.size();
        }
        if (end && branch < g.branches.size()) add(Event::Kind::Leave, at, branch);  // none of them
        if (end) g.after = events.size();
      }
      if (!g.open) continue;
      if (branch == 0) {
        g.at = events.size();
        asks(g);
        add(Event::Kind::If, at);
        before.push_back({now, inside, open});
      } else {
        add(Event::Kind::Said).said = now;
        add(Event::Kind::Jump, at);
        auto& b = before.back();
        if (branch == 1) b.still = b.inside > 0 ? std::max(inside, 0) : 0;
        now = b.now;
        open = b.open;
        inside = b.inside;
        words = 0;
      }
      if (branch < g.branches.size()) g.branches[branch].entry = events.size();
      if (!end) continue;
      if (branch < g.branches.size()) {  // none of them
        add(Event::Kind::Said).said = now;
        add(Event::Kind::Jump, at);
      }
      g.after = events.size();
      open = std::move(before.back().open);
      open.resize(static_cast<std::size_t>(std::max(0, static_cast<int>(open.size()) + g.branches.front().depth)));
      const int still = before.back().still;
      before.pop_back();
      fresh();
      inside = still;
      now.joined = true;
      continue;
    }
    const auto word = code.substr(t.from, t.to - t.from);
    if (now.from == npos) {
      now.from = t.from;
      now.indent = indent(code, t.from);
      generic = false;
    }
    generic = generic || (word == "template" && inside == 0);
    if (t.kind == 'w') {
      if (inside == 0) {
        now.old_head = now.old_head || tail;
        tail = tail || (last.kind == ')' && now.call && !now.step && last.from > now.from);
        ++words;
        if (kTypes.contains(word)) {
          now.type = true;
          now.value = false;  // template <class T = int> class Ring {
          typed = words;
        }
        named = named || word == "operator";
        // Not of void f() requires (sizeof(T) > 1) {
        now.needs = word == "requires" && last.kind != ')' && last.kind != '>' && (last.kind != 'w' || code.substr(last.from, last.to - last.from) == "requires");
      }
      now.step = now.step || kSteps.contains(word);
      if (word == "extern" || (word == "namespace" && !now.named)) now.place = last.kind == 'w' && last.from >= now.from && code.substr(last.from, last.to - last.from) == "inline" ? last.from : t.from;
      now.named = now.named || word == "namespace";
      linkage = word == "extern";
      now.linked = false;
    } else if (t.kind == '(') {
      static const std::set<std::string_view> kSaid = {"alignas", "__attribute__", "__declspec"};
      if (inside++ == 0) {
        now.type = now.type && (based || last.kind == 'w') && (based || words == typed + 1 || kSaid.contains(code.substr(last.from, last.to - last.from)));
        now.words = static_cast<std::uint8_t>(std::clamp<int>(words, now.words, 9));
        words = 0;
        now.value = now.value && !generic;  // template <int N = 4> int f(
      }
      now.call = true;
      tail = false;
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
      int still = e.in_call ? inside : 0;
      if (t.kind == '{') {
        open.push_back(inside);
      } else if (t.kind == '}') {
        e.then = behind(t, static_cast<std::size_t>(line - lines_.begin()));
        if (e.then == Event::Then::Sign && !open.empty()) still = open.back();
        if (!open.empty()) open.pop_back();
      }
      fresh();
      inside = still;
      now.joined = e.then == Event::Then::Sign;
    } else if (inside == 0) {
      based = based || (t.kind == ':' && now.type && last.kind != ')');
      sign(t);
    }
    last = t;
  }
}

}  // namespace kk::analysis
