// Branches of an #if that do not close the braces they open: "#ifdef A\n if (a) {\n#else\n if (b) {\n#endif ... }".
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "cpp_tokens.hpp"
#include "definitions.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/text.hpp"

namespace kk::analysis {

namespace {

constexpr std::size_t kMaxWays = 64;    // of one place
constexpr std::size_t kMaxGuessed = 5;  // conditions

// Goes through the code with its tokens: which of the open braces are of a namespace or of extern "C".
class Places {
 public:
  void take(const Token& t, std::string_view word) {
    if (t.kind == '{') open_.push_back(named_ || (last_ == 's' && linkage_));
    if (t.kind == '}' && !open_.empty()) open_.pop_back();
    if (t.kind == '{' || t.kind == '}' || t.kind == ';' || t.kind == '(' || t.kind == '=') named_ = linkage_ = false;
    if (t.kind == 'w' && word == "namespace") named_ = true;
    if (t.kind == 'w') linkage_ = word == "extern";
    last_ = t.kind;
  }
  [[nodiscard]] const std::vector<bool>& open() const { return open_; }
  [[nodiscard]] bool only_places() const { return std::ranges::all_of(open_, [](bool x) { return x; }); }

 private:
  std::vector<bool> open_;
  bool named_ = false, linkage_ = false;  // the statement says so
  char last_ = 0;
};

struct Condition {
  std::string name;  // "": always true, the #else
  bool holds = true;  // #ifndef, #if !A: the branch is taken where it does not
};

struct Branch {
  Condition when;
  std::size_t line = 0, from = 0, to = 0;  // where its directive begins, its code
  int depth = 0, low = 0;                  // the braces it leaves open; below 0: it closes those of others
  int own = 0;                             // those without the #ifs in it
  std::vector<std::size_t> inner;          // the #ifs in it
  bool seen = false;                       // one of the texts has it
  bool empty = false, closes_only = false;  // it has no code, nothing but "}"
  bool place = false;                      // what it leaves open is a namespace or extern "C"
  bool only_place = false;                 // and it has nothing else
  std::string head;                        // the name of what its first open brace belongs to: of a function, of a class
};

struct Group {
  std::vector<Branch> branches;
  std::size_t end = 0;    // behind the #endif
  bool open = false;      // a branch does not close what it opens, or closes what it did not open
  bool one_of = false;    // #if, #elif and no #else, and each opens the same: one of them is always there
  bool border = false;    // it only begins or ends a namespace or extern "C"
  bool language = false;  // #ifdef __cplusplus / extern "C" { / #endif, or its end: the code is the same without it
  [[nodiscard]] std::size_t begin() const { return branches.front().line; }
};

// A line of the preprocessor without its comments.
std::string without_comments(std::string_view line) {
  std::string out;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const auto rest = line.substr(i);
    if (rest.starts_with("//")) break;
    if (rest.starts_with("/*")) {
      const auto end = line.find("*/", i + 2);
      if (end == npos) break;
      i = end + 1;
      out += ' ';
    } else {
      out += line[i];
    }
  }
  return out;
}

// "defined(A)", "defined A" and "A" are one condition, and so are "!A" and its opposite.
Condition condition(std::string_view word, std::string_view rest) {
  if (word == "else") return {};
  static const std::regex defined(R"(\bdefined\s*(\(\s*(\w+)\s*\)|(\w+)))");
  auto s = std::regex_replace(without_comments(rest), defined, "$2$3");
  std::erase_if(s, [](char c) { return c == '\\' || std::isspace(static_cast<unsigned char>(c)) != 0; });
  Condition out{s, !word.ends_with("ndef")};
  const auto one = [](std::string_view x) { return !x.empty() && std::ranges::all_of(x, word_char); };
  for (;;) {
    auto& n = out.name;
    if (n.starts_with("!") && (one(std::string_view(n).substr(1)) || (n.starts_with("!(") && n.find(')') == n.size() - 1))) {
      n.erase(0, 1);
      out.holds = !out.holds;
    } else if (n.starts_with("(") && n.find(')') == n.size() - 1) {
      n = n.substr(1, n.size() - 2);
    } else {
      return out;
    }
  }
}

class Ways {
 public:
  explicit Ways(std::string_view code) : code_(code) { read(); }

  // The first text is the whole code with one branch of each such #if. The others have what it left out, each only the definitions around it, in
  // their namespaces: a large file is not read again for every branch. Where such #ifs only begin and end a namespace the parser finds its way
  // by itself.
  std::vector<std::string> texts() {
    if (std::ranges::all_of(open_, [&](std::size_t g) { return groups_[g].border; })) return {};
    std::string ground;
    for (const auto& [places, even] : {std::pair(true, true), std::pair(true, false), std::pair(false, true), std::pair(false, false)}) {
      places_kept_ = places;
      even_first_ = even;
      ground = text(0, code_.size(), {}, false);
      if (closed(ground)) break;
      ground.clear();
    }
    std::vector<std::string> names;
    for (const auto& g : groups_) {
      for (const auto& b : g.branches) {
        if (g.open && names.size() < kMaxGuessed && !b.when.name.empty() && std::ranges::find(names, b.when.name) == names.end()) names.push_back(b.when.name);
      }
    }
    for (std::size_t all = 0; ground.empty() && all < (std::size_t{1} << names.size()); ++all) {  // every way the first conditions may be
      for (std::size_t i = 0; i < names.size(); ++i) given_[names[i]] = (all >> i & 1) == 0;
      ground = text(0, code_.size(), {}, false);
      if (!closed(ground)) ground.clear();
    }
    if (ground.empty()) return {};
    took();
    const auto places = places_of(ground);
    std::vector<std::vector<Part>> parts;  // of each place
    for (const auto& p : places) parts.push_back(parts_of(p));
    std::string blanks(code_);
    blank(blanks, 0, blanks.size());
    std::vector<std::string> out{std::move(ground)};
    // The namespaces without what they hold. Left out is one that has only its beginning or only its end in `but`.
    const auto page = [&](const Frame& frame, const Span& but) {
      auto& next = out.emplace_back(blanks);
      for (const auto& s : frame.spaces) {
        if (within(but, s.begin) != within(but, s.end)) continue;
        next.replace(s.begin.first, s.head.size(), s.head);
        next[s.end.first] = '}';
      }
    };
    for (std::size_t f = 0; f < frames_.size(); ++f) {
      for (std::size_t n = 0;; ++n) {
        bool begun = false;
        std::size_t shared = 0;  // the text of all but those that begin or end a namespace
        for (std::size_t i = 0; i < places.size(); ++i) {
          auto at = parts[i].begin();
          for (std::size_t k = 0; at != parts[i].end() && (at->whole || at->frame != f || k++ < n);) ++at;
          if (at == parts[i].end()) continue;
          const bool alone = std::ranges::any_of(frames_[f].spaces, [&](const Space& s) { return within(places[i], s.begin) != within(places[i], s.end); });
          if (alone || shared == 0) page(frames_[f], alone ? places[i] : Span());
          if (!alone && shared == 0) shared = out.size() - 1;
          out[alone ? out.size() - 1 : shared].replace(places[i].first, at->text.size(), at->text);
          begun = true;
        }
        if (!begun) break;
      }
    }
    for (auto& of : parts) {
      for (auto& part : of) {
        if (part.whole) out.push_back(std::move(part.text));
      }
    }
    return out;
  }

  [[nodiscard]] std::vector<Conditional> conditionals() const {
    std::vector<Conditional> out;
    for (const auto& g : groups_) {
      if (g.open && !g.language) out.emplace_back(static_cast<std::uint32_t>(g.begin()), static_cast<std::uint32_t>(g.end));
    }
    return out;
  }

 private:
  using Path = std::vector<std::pair<std::size_t, std::size_t>>;  // an #if and the branch of it, from the outside to the inside
  using Span = std::pair<std::size_t, std::size_t>;
  struct Space {
    Span begin, end;   // "namespace x {" and its "}"
    std::string head;  // the first of them
  };
  struct Frame {
    std::vector<Space> spaces;  // what a text has of namespaces
  };
  struct Part {
    std::string text;
    std::size_t frame = 0;  // the namespaces around it
    bool whole = false;     // it is the whole code
  };

  void read() {
    Tokens in(code_);
    std::vector<std::size_t> around;
    for (Token t = in.next(true); t.kind != 0; t = in.next(true)) {
      if ((t.kind == '{' || t.kind == '}') && !around.empty()) brace(groups_[around.back()].branches.back(), t.kind == '{' ? 1 : -1);
      if (t.kind != '#') continue;
      const auto line = base::trim(code_.substr(t.from + 1, t.to - t.from - 1));
      const auto word = line.substr(0, static_cast<std::size_t>(std::ranges::find_if_not(line, word_char) - line.begin()));
      const auto rest = line.substr(word.size());
      if (word == "if" || word == "ifdef" || word == "ifndef") {
        if (!around.empty()) groups_[around.back()].branches.back().inner.push_back(groups_.size());
        around.push_back(groups_.size());
        groups_.emplace_back().branches.push_back({condition(word, rest), t.from, t.to});
      } else if (!around.empty() && (word.starts_with("el") || word == "endif")) {
        auto& g = groups_[around.back()];
        g.branches.back().to = t.from;
        if (word == "endif") {
          end(g, t);
          around.pop_back();
          if (!around.empty()) brace(groups_[around.back()].branches.back(), g.branches.front());
        } else {
          g.branches.push_back({condition(word, rest), t.from, t.to});
        }
      }
    }
    if (!around.empty()) groups_.clear();  // an #if without an end
    std::size_t behind = 0;
    for (std::size_t i = 0; i < groups_.size(); ++i) {  // those in no other such #if
      if (!groups_[i].open || groups_[i].begin() < behind) continue;
      open_.push_back(i);
      behind = groups_[i].end;
    }
    borders();
    const auto of_c = [&](const Group& g) { return g.branches.front().when.name == "__cplusplus" && g.branches.front().when.holds; };
    const bool only_c = std::ranges::all_of(groups_, [&](const Group& g) { return !of_c(g) || !g.branches.front().place || kinds(g.branches.front()) == "ws{"; });  // extern "C" and no namespace
    for (auto& g : groups_) g.language = only_c && g.border && of_c(g);
  }

  void end(Group& g, const Token& t) const {
    g.end = t.to;
    if (!g.branches.back().when.name.empty()) g.branches.push_back({{}, t.from, t.from, t.from});  // none of them
    g.open = std::ranges::any_of(g.branches, [](const Branch& b) { return b.depth != 0 || b.low < 0; });
    if (!g.open) return;
    for (auto& b : g.branches) {
      const auto all = kinds(b);
      b.seen = b.empty = all.empty();  // there is nothing to read in it
      b.closes_only = !b.empty && all.find_first_not_of('}') == std::string::npos;
      look_at_open(b);
    }
    const auto& first = g.branches.front();
    const bool no_else = g.branches.back().line == g.branches.back().to;
    g.one_of = no_else && g.branches.size() > 2 && std::all_of(g.branches.begin(), std::prev(g.branches.end()), [&](const Branch& b) { return b.depth == first.depth && b.low == first.low; });
    g.border = g.branches.size() == 2 && g.branches[1].empty && (first.only_place || first.closes_only);
  }

  // A "}" in an #if ends a namespace where one that began in an #if is the last thing open; else it is the end of a function or of a loop.
  void borders() {
    std::vector<std::size_t> asked;
    std::ranges::copy_if(open_, std::back_inserter(asked), [&](std::size_t g) { return groups_[g].border && groups_[g].branches.front().closes_only; });
    for (const auto g : asked) groups_[g].border = false;
    for (int pass = 0; pass < 4 && !asked.empty(); ++pass) {  // "#ifdef A } #endif #ifndef A } #endif": never both
      truth_ = {{"0", false}, {"1", true}};
      for (const auto g : asked) choose(groups_[g], 0);
      std::vector<bool> began;  // of each open brace: in such an #if
      Tokens in(code_);
      auto next = open_.begin();
      for (Token t = in.next(); t.kind != 0 || next != open_.end(); t = in.next()) {
        if (next != open_.end() && t.from >= groups_[*next].begin()) {
          auto& g = groups_[*next];
          const auto [at, depth] = goes_through(g);
          if (at == 0 && std::erase(asked, *next) != 0) {
            g.border = depth < 0 && began.size() >= static_cast<std::size_t>(-depth) && std::all_of(began.end() + depth, began.end(), [](bool x) { return x; });
          }
          for (int i = 0; i < depth; ++i) began.push_back(g.branches[at].place);
          for (int i = 0; i < -depth && !began.empty(); ++i) began.pop_back();
          in.go(g.end);
          ++next;
          continue;
        }
        if (t.kind == '{') began.push_back(false);
        if (t.kind == '}' && !began.empty()) began.pop_back();
      }
    }
  }

  // The branch that is taken, a namespace before others, and the braces it leaves open then.
  std::pair<std::size_t, int> goes_through(const Group& g) {
    const auto place = std::ranges::find_if(g.branches, [&](const Branch& b) { return b.place && holds(b.when) != false; });
    const auto at = place != g.branches.end() ? static_cast<std::size_t>(place - g.branches.begin()) : pick(g, false);
    choose(g, at);
    int depth = g.branches[at].own;
    for (const auto i : g.branches[at].inner) depth += goes_through(groups_[i]).second;
    return {at, depth};
  }

  static bool never(const Branch& b) { return b.when.name == (b.when.holds ? "0" : "1"); }

  // The kinds of its words and signs.
  [[nodiscard]] std::string kinds(const Branch& b) const {
    std::string out;
    Tokens in(code_.substr(0, b.to));
    in.go(b.from);
    for (Token t = in.next(); t.kind != 0; t = in.next()) out += t.kind;
    return out;
  }

  // Of the #ifs in it all but the first branch: its depth goes by that one.
  void other_branches(const Branch& b, std::vector<Span>& out) const {
    for (const auto i : b.inner) {
      const auto& g = groups_[i];
      other_branches(g.branches.front(), out);
      if (g.branches.size() > 1) out.emplace_back(g.branches[1].line, g.end);
    }
  }

  // What the braces belong to that it leaves open.
  void look_at_open(Branch& b) const {
    static const std::set<std::string_view> steps = {"if", "else", "for", "while", "do", "switch", "case", "default", "try", "catch", "return"};
    Places places;
    std::vector<std::string> heads;
    std::string name, words;  // what stands before the "(" of the statement, all of it
    bool more = false, step = false;
    int inside = 0;
    Tokens in(code_.substr(0, b.to));
    in.go(b.from);
    std::vector<Span> others;
    other_branches(b, others);
    auto other = others.begin();
    for (Token t = in.next(); t.kind != 0; t = in.next()) {
      while (other != others.end() && other->second <= t.from) ++other;
      if (other != others.end() && other->first <= t.from) {
        in.go(other->second);
        continue;
      }
      const auto word = code_.substr(t.from, t.to - t.from);
      places.take(t, word);
      if (t.kind == '(' && inside++ == 0 && name.empty()) name = words;
      if (t.kind == ')') --inside;
      if (t.kind == '{') heads.push_back(step ? std::string() : name.empty() ? words : name.substr(name.rfind(' ') + 1));
      if (t.kind == '}' && !heads.empty()) heads.pop_back();
      more = more || inside > 0 || t.kind == ';' || (t.kind == '}' && !heads.empty());
      if (t.kind == '{' || t.kind == '}' || t.kind == ';') {
        name.clear();
        words.clear();
        step = false;
        inside = 0;
      } else if (inside == 0 && t.kind != ')') {
        step = step || steps.contains(word);
        words += (words.empty() ? "" : " ") + std::string(word);
      }
    }
    b.place = b.low == 0 && b.depth > 0 && places.only_places();
    b.only_place = b.place && !more && words.empty() && static_cast<int>(heads.size()) == b.depth;
    if (!b.place && b.low == 0 && !heads.empty()) b.head = heads.front();
  }

  static void brace(Branch& b, int n) {
    b.own += n;
    b.depth += n;
    b.low = std::min(b.low, b.depth);
  }
  static void brace(Branch& b, const Branch& inner) {
    b.low = std::min(b.low, b.depth + inner.low);
    b.depth += inner.depth;
  }

  // Every brace has its other one.
  static bool closed(std::string_view text) {
    Tokens in(text);
    int depth = 0;
    for (Token t = in.next(); t.kind != 0 && depth >= 0; t = in.next()) depth += t.kind == '{' ? 1 : t.kind == '}' ? -1 : 0;
    return depth == 0;
  }

  static bool within(const Span& a, const Span& b) { return a.first < b.second && b.first < a.second; }

  // The definitions that hold such an #if with a branch that is still to be read.
  std::vector<Span> places_of(std::string_view ground) {
    struct End {
      std::size_t at = 0;       // behind a ";" or "}" outside of every definition, or behind the "{" of a namespace
      std::size_t whole = 0;    // behind what may go on after the "}": typedef struct { ... } Ring;
      std::size_t next = npos;  // where the code goes on
      bool space = false;       // of a namespace: nothing before it goes on to here
    };
    std::vector<End> ends;
    std::vector<bool> begun;  // the open braces: of a namespace
    Places places;
    Tokens in(ground);
    std::size_t inside = 0;  // in how many braces of definitions
    std::size_t chain = 0;   // the first of the ends that wait for a ";"
    bool first = true, going_on = false, value = false;  // value: it has a "="
    auto next = open_.begin();
    for (Token t = in.next(); t.kind != 0; t = in.next()) {
      for (; next != open_.end() && groups_[*next].begin() <= t.from; ++next) at_level(*next, inside == 0);
      first = t.kind == ';' || t.kind == '{' || t.kind == '}';
      if (!ends.empty() && ends.back().next == npos) ends.back().next = t.from;
      places.take(t, ground.substr(t.from, t.to - t.from));
      if (t.kind == '{') {
        const bool space = inside == 0 && places.open().back();
        begun.push_back(space);
        if (space) ends.push_back({.at = t.to, .whole = t.to, .space = true});
        if (inside == 0) going_on = going_on && value;  // struct { ... } ring = { 1 };
        inside += space ? 0 : 1;
      } else if (t.kind == '}' && !begun.empty()) {
        const bool space = begun.back();
        begun.pop_back();
        inside -= space ? 0 : 1;
        if (inside == 0) {
          if (!going_on) chain = ends.size();
          ends.push_back({.at = t.to, .whole = t.to, .space = space});
          going_on = !space;
        }
      } else if (t.kind == ';' && inside == 0) {
        for (auto i = chain; going_on && i < ends.size(); ++i) ends[i].whole = t.to;
        ends.push_back({.at = t.to, .whole = t.to});
        going_on = false;
      }
      if (inside == 0) value = t.kind == '=' || (value && !first);
    }
    for (; next != open_.end(); ++next) at_level(*next, inside == 0);
    frames_ = {frame_of(ground)};
    known_[choices()] = 0;
    std::vector<Span> out;
    for (const auto g : open_) {
      if (groups_[g].language || !first_unseen({g})) continue;
      const auto before = std::ranges::upper_bound(ends, groups_[g].begin(), {}, &End::at);
      auto after = std::ranges::lower_bound(ends, groups_[g].end, {}, &End::at);
      // What the #if ends with may be an end already: what follows is no part of it.
      if (after != ends.begin() && std::prev(after)->at > groups_[g].begin() && std::prev(after)->next >= groups_[g].end) --after;
      // A "}" in another such #if: that one belongs to what it ends, with those behind it that the first text has nothing of.
      const auto from = before == ends.begin() ? 0 : std::min(std::prev(before)->next, groups_[g].begin());
      auto to = after == ends.end() ? code_.size() : after->space ? groups_[g].end : std::max(after->whole, groups_[g].end);
      if (after != ends.end() && !after->space && std::ranges::any_of(open_, [&](std::size_t h) { return groups_[h].border && groups_[h].begin() >= after->at && groups_[h].begin() < to; })) to = after->at;
      const auto last = std::ranges::upper_bound(ends, to, {}, &End::at);
      const auto goes_on = last == ends.begin() ? to : std::min(std::prev(last)->next, code_.size());
      for (const auto h : open_) {
        if (groups_[h].end > to && (groups_[h].begin() < to || (groups_[h].end <= goes_on && !groups_[h].border))) to = groups_[h].end;
      }
      const Span p{from, to};
      if (!out.empty() && p.first < out.back().second) out.back().second = std::max(out.back().second, p.second);
      else out.push_back(p);
    }
    return out;
  }

  // The namespaces of a text, as far as they stand in no definition.
  static Frame frame_of(std::string_view text) {
    Frame out;
    std::vector<std::pair<std::size_t, bool>> begun;  // the open braces: where the statement before it begins, of a namespace
    std::vector<Space> waiting;
    Places places;
    Tokens in(text);
    std::size_t inside = 0, from = 0;
    bool first = true;
    for (Token t = in.next(); t.kind != 0; t = in.next()) {
      if (first) from = t.from;
      first = t.kind == ';' || t.kind == '{' || t.kind == '}';
      places.take(t, text.substr(t.from, t.to - t.from));
      if (t.kind == '{') {
        const bool space = inside == 0 && places.open().back();
        begun.emplace_back(from, space);
        if (space) waiting.push_back({{from, t.to}, {}, std::string(text.substr(from, t.to - from))});
        else ++inside;
      } else if (t.kind == '}' && !begun.empty()) {
        if (begun.back().second) {
          waiting.back().end = {t.from, t.to};
          out.spaces.push_back(std::move(waiting.back()));
          waiting.pop_back();
        } else {
          --inside;
        }
        begun.pop_back();
      }
    }
    return out;
  }

  // The branches the last text takes of the #ifs that stand outside of every definition: they say which namespaces it is in.
  std::vector<std::size_t> choices() {
    std::vector<std::size_t> out;
    for (const auto g : outside_) {
      out.push_back(pick(groups_[g], false));
      choose(groups_[g], out.back());
    }
    return out;
  }

  // The namespaces that go with the last text.
  std::size_t frame() {
    if (outside_.empty()) return 0;
    const auto [at, fresh] = known_.try_emplace(choices(), 0);
    if (!fresh) return at->second;
    std::string all(code_);
    const auto taken = taken_;
    for (const auto g : open_) keep(g, all, 0, false);
    taken_ = taken;
    if (!closed(all)) return 0;
    at->second = frames_.size();
    frames_.push_back(frame_of(all));
    return at->second;
  }

  // Outside of every definition a branch that only begins or ends a namespace has nothing to read.
  void at_level(std::size_t group, bool outside) {
    if (!outside || groups_[group].language) return;
    auto& all = groups_[group].branches;
    if (std::ranges::any_of(all, [](const Branch& b) { return b.place || (b.low < 0 && !b.closes_only); })) outside_.push_back(group);
    for (auto& b : all) b.seen = b.seen || b.only_place || b.closes_only;
  }

  // The code of one place, once for each branch the text before did not have; with as many new ones at a time as go together.
  std::vector<Part> parts_of(const Span& place) {
    const auto [from, to] = place;
    std::vector<std::size_t> here;
    std::ranges::copy_if(open_, std::back_inserter(here), [&](std::size_t g) { return groups_[g].begin() >= from && groups_[g].end <= to; });
    std::vector<Part> out;
    read_all(here, {}, place, out);
    // Functions with different names and one body: each is read with every branch in it.
    std::vector<std::pair<Path, std::size_t>> heads;
    heads_in(here, {}, heads);
    for (const auto& [path, g] : heads) {
      for (std::size_t b = 0; b < groups_[g].branches.size(); ++b) {
        if (groups_[g].branches[b].head.empty()) continue;
        auto with = path;
        with.emplace_back(g, b);
        for (std::size_t level = 0; level <= path.size(); ++level) {  // what follows it, and what follows the #ifs it stands in
          const auto& all = level == 0 ? here : groups_[path[level - 1].first].branches[path[level - 1].second].inner;
          std::vector<std::size_t> behind;
          std::ranges::copy_if(all, std::back_inserter(behind), [&](std::size_t x) { return groups_[x].begin() >= groups_[g].end; });
          for (const auto x : behind) read_with(x, with);
          read_all(behind, with, place, out);
        }
      }
    }
    return out;
  }

  void read_all(const std::vector<std::size_t>& here, const Path& with, const Span& place, std::vector<Part>& out) {
    const auto [from, to] = place;
    while (out.size() < kMaxWays) {
      auto wanted = first_unseen(here);
      if (!wanted) break;
      const auto last = wanted->back();
      wanted->insert(wanted->begin(), with.begin(), with.end());
      // With other new branches, alone, in the whole code where the #ifs around it decide on a namespace, and with its braces closed at the #endif.
      enum class How { News, Alone, WholeNews, Whole, Ended };
      for (const auto how : {How::News, How::Alone, How::WholeNews, How::Whole, How::Ended}) {
        const bool whole = how == How::WholeNews || how == How::Whole;
        if (whole && outside_.empty()) continue;
        auto part = text(whole ? 0 : from, whole ? code_.size() : to, *wanted, how == How::News || how == How::WholeNews);
        if (!with.empty() && !std::ranges::all_of(*wanted, [&](const auto& x) { return std::ranges::find(taken_, x) != taken_.end(); })) break;  // they never go together
        if (how == How::Ended) end_braces(part, from, last);
        if (!closed(part)) continue;
        took();
        out.push_back({std::move(part), whole ? 0 : frame(), whole});
        break;
      }
      groups_[last.first].branches[last.second].seen = true;  // or never: no text with it closes its braces
    }
  }

  // The #ifs of which two branches begin functions with different names, and the way to them.
  void heads_in(const std::vector<std::size_t>& groups, const Path& path, std::vector<std::pair<Path, std::size_t>>& out) const {
    for (const auto g : groups) {
      const auto& all = groups_[g].branches;
      const auto named = std::ranges::find_if(all, [](const Branch& b) { return !b.head.empty(); });
      if (named != all.end() && std::ranges::any_of(all, [&](const Branch& b) { return !b.head.empty() && b.head != named->head; })) out.emplace_back(path, g);
      for (std::size_t b = 0; b < all.size(); ++b) {
        auto deeper = path;
        if (groups_[g].open) deeper.emplace_back(g, b);
        heads_in(all[b].inner, deeper, out);
      }
    }
  }

  // Only what was in a text together with `with` counts as read.
  void read_with(std::size_t group, const Path& with) {
    auto& g = groups_[group];
    for (std::size_t b = 0; b < g.branches.size(); ++b) {
      const auto has = [&](const Path& text, const auto& x) { return std::ranges::find(text, x) != text.end(); };
      if (g.open) {
        g.branches[b].seen = g.branches[b].closes_only || g.branches[b].empty || std::ranges::any_of(had_, [&](const Path& text) {
          return has(text, std::pair(group, b)) && std::ranges::all_of(with, [&](const auto& x) { return has(text, x); });
        });
      }
      for (const auto i : g.branches[b].inner) read_with(i, with);
    }
  }

  // What a branch opens and no other code closes ends with it: its calls are read all the same.
  void end_braces(std::string& part, std::size_t base, const std::pair<std::size_t, std::size_t>& of) const {
    const auto& g = groups_[of.first];
    const auto& b = g.branches[of.second];
    const auto many = static_cast<std::size_t>(std::max(b.depth, 0));
    if (b.low < 0 || many > 6 || g.end < base + 6 || g.end - base > part.size()) return;  // "#endif" has six places
    part.replace(part.find_last_not_of('\n', g.end - base - 1) + 1 - many, many, std::string(many, '}'));
  }

  // The code from `from` to `to` with the branches `wanted` leads to; `news`: of the other #ifs too a branch that was not read yet.
  std::string text(std::size_t from, std::size_t to, const Path& wanted, bool news) {
    truth_ = {{"0", false}, {"1", true}};
    taken_.clear();
    for (const auto& [g, b] : wanted) choose(groups_[g], b);
    truth_.insert(given_.begin(), given_.end());
    for (const auto& g : groups_) {
      const auto place = std::ranges::find(g.branches, true, &Branch::place);
      if (places_kept_ && g.open && !g.language && place != g.branches.end()) choose(g, static_cast<std::size_t>(place - g.branches.begin()));
    }
    std::string out(code_.substr(from, to - from));
    for (const auto& g : groups_) {  // the #endif of this one is elsewhere
      if (g.open || g.end <= from || g.begin() >= to || (g.begin() >= from && g.end <= to)) continue;
      for (const auto& b : g.branches) blank(out, b.line, b.from, from);
      blank(out, g.branches.back().to, g.end, from);
    }
    for (const auto g : open_) {
      if (groups_[g].end > from && groups_[g].begin() < to) keep(g, out, from, news);
    }
    return out;
  }

  void took() {
    for (const auto& [g, b] : taken_) groups_[g].branches[b].seen = true;
    had_.push_back(taken_);
  }

  [[nodiscard]] std::optional<bool> holds(const Condition& c) const {
    if (c.name.empty()) return true;
    const auto it = truth_.find(c.name);
    return it == truth_.end() ? std::nullopt : std::optional(it->second == c.holds);
  }

  // Of two #ifs with one condition the same branch is taken.
  void choose(const Group& g, std::size_t branch) {
    for (std::size_t i = 0; i <= branch; ++i) {
      if (const auto& c = g.branches[i].when; !c.name.empty()) truth_.try_emplace(c.name, (i == branch) == c.holds);
    }
  }

  // The branches that lead to the first one no text has. One that is never compiled (#if 0) is not waited for.
  [[nodiscard]] std::optional<Path> first_unseen(const std::vector<std::size_t>& groups) const {
    for (const auto g : groups) {
      if (groups_[g].language) continue;
      const bool open = groups_[g].open;
      for (std::size_t b = 0; b < groups_[g].branches.size(); ++b) {
        const auto& x = groups_[g].branches[b];
        if (open && never(x)) continue;
        if (open && !x.seen) return Path{{g, b}};
        if (auto deeper = first_unseen(x.inner)) {
          if (open) deeper->insert(deeper->begin(), {g, b});
          return deeper;
        }
      }
    }
    return std::nullopt;
  }

  [[nodiscard]] std::size_t pick(const Group& g, bool news) const {
    std::vector<std::size_t> may;
    for (std::size_t b = 0; b < g.branches.size(); ++b) {
      const auto is = holds(g.branches[b].when);
      if (is != false) may.push_back(b);
      if (is == true) break;
    }
    const auto first = [&](const auto& like) { return std::ranges::find_if(may, [&](std::size_t b) { return like(g.branches[b]); }); };
    auto at = news ? first([&](const Branch& b) { return !b.seen || first_unseen(b.inner); }) : may.end();
    if (at == may.end() && even_first_ && !g.one_of) at = first([](const Branch& b) { return b.depth == 0 && b.low == 0; });
    return at != may.end() ? *at : may.empty() ? g.branches.size() - 1 : may.front();
  }

  void keep(std::size_t group, std::string& out, std::size_t from, bool news) {
    const auto& g = groups_[group];
    if (g.language) return blank(out, g.begin(), g.end, from);
    if (!g.open) {
      for (const auto& b : g.branches) {
        for (const auto i : b.inner) keep(i, out, from, news);
      }
      return;
    }
    const auto at = pick(g, news);
    choose(g, at);
    taken_.emplace_back(group, at);
    const auto& b = g.branches[at];
    blank(out, g.begin(), b.from, from);
    blank(out, b.to, g.end, from);
    for (const auto i : b.inner) keep(i, out, from, news);
  }

  // `out` begins at `base` of the code.
  static void blank(std::string& out, std::size_t from, std::size_t to, std::size_t base = 0) {
    for (auto i = std::max(from, base); i < std::min(to, base + out.size()); ++i) {
      if (out[i - base] != '\n') out[i - base] = ' ';
    }
  }

  std::string_view code_;
  std::vector<Group> groups_;      // by their #if
  std::vector<std::size_t> open_;  // that do not close their braces, in no other of this kind
  std::map<std::string, bool, std::less<>> truth_;
  std::map<std::string, bool, std::less<>> given_;  // where the code closes its braces only so
  Path taken_;                // in the last text
  std::vector<Path> had_;     // in each text
  std::vector<std::size_t> outside_;  // the #ifs outside of every definition that may begin a namespace: "namespace b {", "} namespace b {"
  std::vector<Frame> frames_;         // the first is that of the first text
  std::map<std::vector<std::size_t>, std::size_t> known_;  // the frame of each of the choices made in them
  bool places_kept_ = true;  // the branch that begins a namespace is taken where nothing else is said,
  bool even_first_ = true;   // else one that leaves no brace open
};

void add(std::vector<std::string>& to, const std::vector<std::string>& more, bool sorted) {
  for (const auto& x : more) {
    if (std::ranges::find(to, x) == to.end()) to.push_back(x);
  }
  if (sorted) std::ranges::sort(to);
}

struct Joined {
  DefFact fact;
  ByteSpan bytes;
  int way = 0;        // the last text it was in
  bool whole = true;  // in one of them the parser followed all of it
};

// What stands in `of` and in none of `holes`, without comments and with `own` left out: the hash of code that no single text has as it is.
struct Piece {
  std::string tokens;
  bool code = false;  // more than lines of the preprocessor
};
void add_piece(Piece& out, std::string_view code, const ByteSpan& of, std::vector<ByteSpan> holes, std::string_view own, bool only_lines = false) {
  std::ranges::sort(holes);
  auto hole = holes.begin();
  Tokens in(code);
  in.go(of.first);
  for (Token t = in.next(true); t.kind != 0 && t.from < of.second; t = in.next(true)) {
    while (hole != holes.end() && hole->second <= t.from) ++hole;
    if (hole != holes.end() && hole->first <= t.from) {
      in.go(hole->second);
      continue;
    }
    if (only_lines && t.kind != '#') continue;
    const auto said = code.substr(t.from, t.to - t.from);
    if (t.kind == '#') out.tokens += base::join(base::split_ws(without_comments(said)), " ");
    else if (t.kind == 'w' && said == own) out.tokens += '\x02';
    else out.tokens += said;
    out.tokens += '\x1f';
    out.code = out.code || t.kind != '#';
  }
}

bool meet(const DefFact& a, int from, int to) { return a.from <= to && from <= a.to; }

}  // namespace

std::vector<std::string> ways_through(std::string_view code, std::vector<Conditional>& open) {
  Ways ways(code);
  auto out = ways.texts();
  open = ways.conditionals();
  return out;
}

FileFacts joined(std::vector<Parsed> ways, const std::vector<Conditional>& open, Parsed before, std::string_view code) {
  FileFacts out;
  std::vector<Joined> defs;
  std::map<std::string, std::vector<std::size_t>, std::less<>> by_name;
  const auto put = [&](DefFact d, const ByteSpan& bytes, int way, bool whole) {
    by_name[d.kind + " " + d.name].push_back(defs.size());
    defs.push_back({std::move(d), bytes, way, whole});
  };
  const auto same = [&](const DefFact& d, int way) -> Joined* {
    const auto it = by_name.find(d.kind + " " + d.name);
    if (it == by_name.end()) return nullptr;
    const auto at = std::ranges::find_if(it->second, [&](std::size_t i) { return defs[i].way != way && meet(defs[i].fact, d.from, d.to); });
    return at == it->second.end() ? nullptr : &defs[*at];
  };
  int way = 0;
  for (auto& [w, bytes, broken] : ways) {
    ++way;
    for (std::size_t i = 0; i < w.defs.size(); ++i) {
      auto& d = w.defs[i];
      const bool whole = std::ranges::none_of(broken, [&](const std::pair<int, int>& x) { return d.from <= x.first && x.second <= d.to; });
      auto* j = same(d, way);
      if (j == nullptr) {
        put(std::move(d), bytes[i], way, whole);
        continue;
      }
      auto& f = j->fact;
      if (whole || !j->whole) {  // where the parser lost its way the end of a function is a guess
        f.from = j->whole == whole ? std::min(f.from, d.from) : d.from;
        f.to = j->whole == whole ? std::max(f.to, d.to) : d.to;
        j->bytes = j->whole == whole ? ByteSpan(std::min(j->bytes.first, bytes[i].first), std::max(j->bytes.second, bytes[i].second)) : bytes[i];
        if (whole && !j->whole) f.hash = d.hash;
      }
      j->way = way;
      j->whole = j->whole || whole;
      f.hidden = f.hidden && d.hidden;
      add(f.calls, d.calls, true);
      add(f.uses, d.uses, true);
      add(f.also, d.also, false);
      add(f.flows, d.flows, true);
      add(f.writes, d.writes, true);
    }
  }
  std::map<int, int> whole;  // the lines of such definitions, by the first
  for (const auto& j : defs) {
    if (j.whole) whole[j.fact.from] = std::max(whole[j.fact.from], j.fact.to);
  }
  for (auto it = whole.begin(); it != whole.end();) {  // those that touch are one
    const auto next = std::next(it);
    if (next == whole.end() || next->first > it->second) {
      ++it;
      continue;
    }
    it->second = std::max(it->second, next->second);
    whole.erase(next);
  }
  const auto known = [&](int line) {
    const auto it = whole.upper_bound(line);
    return it != whole.begin() && line <= std::prev(it)->second;
  };
  for (std::size_t i = 0; i < before.facts.defs.size(); ++i) {
    auto& d = before.facts.defs[i];
    if (known(d.from) || known(d.to) || same(d, 0) != nullptr) continue;
    if (d.kind == "function") {
      for (auto& j : defs) {  // no function holds another: this one went on past its end
        if (j.whole || j.fact.kind != "function" || j.fact.from >= d.from || d.from > j.fact.to) continue;
        j.fact.to = d.from - 1;
        j.bytes.second = std::max(j.bytes.first, before.bytes[i].first);
      }
    }
    put(std::move(d), before.bytes[i], 0, false);
  }
  // A definition such an #if stands in, or that begins in one: no text has all of it. Its hash is that of its code, with the lines of the #if and
  // without the other definitions in it. What stands in the #if and in no definition is hashed with the rest of the file.
  const auto in = [](const ByteSpan& a, const ByteSpan& b) { return b.first <= a.first && a.second <= b.second; };
  const auto apart = [](const ByteSpan& a, const ByteSpan& b) { return a.second <= b.first || b.second <= a.first; };
  const auto parted = [&](const ByteSpan& d, const Conditional& c) { return !apart(d, c) && !in(d, c); };
  std::vector<std::string> hashes(defs.size());
  for (std::size_t i = 0; i < defs.size(); ++i) {
    const auto& d = defs[i];
    std::vector<Conditional> of;
    std::ranges::copy_if(open, std::back_inserter(of), [&](const Conditional& c) { return parted(d.bytes, c); });
    if (of.empty()) continue;
    std::vector<ByteSpan> holes;
    for (const auto& j : defs) {
      if (j.bytes == d.bytes || !in(j.bytes, d.bytes)) continue;
      if (d.fact.kind == "type" || std::ranges::any_of(of, [&](const Conditional& c) { return in(j.bytes, c); })) holes.push_back(j.bytes);
    }
    std::erase_if(of, [&](const Conditional& c) { return std::ranges::any_of(holes, [&](const ByteSpan& h) { return in(c, h); }); });  // of a method
    if (of.empty()) continue;
    const auto own = std::string_view(d.fact.name).substr(d.fact.name.rfind(':') + 1);
    Piece piece;
    for (const auto& c : of) {
      if (c.first < d.bytes.first) add_piece(piece, code, {c.first, d.bytes.first}, {}, {}, true);
    }
    add_piece(piece, code, d.bytes, holes, own);
    for (const auto& c : of) {
      if (c.second > d.bytes.second) add_piece(piece, code, {d.bytes.second, c.second}, {}, {}, true);
    }
    hashes[i] = base::xxh3_hex(piece.tokens);
  }
  std::vector<std::string> rest;
  if (!ways.front().facts.rest.empty()) rest.push_back(ways.front().facts.rest);
  for (const auto& c : open) {
    std::vector<ByteSpan> holes;
    bool stands_out = true;  // it is no part of a definition
    for (const auto& j : defs) {
      if (apart(j.bytes, c)) continue;
      holes.push_back(j.bytes);
      stands_out = stands_out && in(j.bytes, c);
    }
    Piece piece;
    add_piece(piece, code, c, std::move(holes), {});
    if (piece.code || stands_out) rest.push_back(base::xxh3_hex(piece.tokens));
  }
  for (std::size_t i = 0; i < defs.size(); ++i) {
    if (!hashes[i].empty()) defs[i].fact.hash = std::move(hashes[i]);
    out.defs.push_back(std::move(defs[i].fact));
  }
  out.rest = rest.size() > 1 ? base::xxh3_hex(base::join(rest, "\n")) : rest.empty() ? std::string() : rest.front();
  // A symbol or a call several texts have is one; two in one text are two.
  std::set<std::tuple<std::string, std::string, int, std::string, std::string>> had;  // a symbol without its scope: a namespace may be left out
  const auto take = [&](FileFacts& from, bool all) {
    auto now = had;
    for (auto& s : from.symbols) {
      std::tuple key(s.kind, s.name, s.line, std::string(), s.signature);
      if (had.contains(key) || (!all && known(s.line))) continue;
      now.insert(std::move(key));
      out.symbols.push_back(std::move(s));
    }
    for (auto& r : from.refs) {
      std::tuple key(r.kind + " of", r.target, r.line, r.scope, r.on);
      if (had.contains(key) || (!all && known(r.line))) continue;
      now.insert(std::move(key));
      out.refs.push_back(std::move(r));
    }
    had = std::move(now);
  };
  for (auto& w : ways) take(w.facts, true);
  take(before.facts, false);
  std::ranges::stable_sort(out.defs, {}, &DefFact::from);
  std::ranges::stable_sort(out.symbols, {}, &SymbolFact::line);
  std::ranges::stable_sort(out.refs, {}, &RefFact::line);
  return out;
}

}  // namespace kk::analysis
