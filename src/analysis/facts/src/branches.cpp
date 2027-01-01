// Branches of an #if that do not close the braces they open: "#ifdef A\n if (a) {\n#else\n if (b) {\n#endif ... }".
#include <algorithm>
#include <cstddef>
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

constexpr std::size_t kMaxWays = 16;  // of one place

struct Condition {
  std::string name;  // "": always true, the #else
  bool holds = true;  // #ifndef, #if !A: the branch is taken where it does not
};

struct Branch {
  Condition when;
  std::size_t line = 0, from = 0, to = 0;  // where its directive begins, its code
  int depth = 0, low = 0;                  // the braces it leaves open; below 0: it closes those of others
  std::vector<std::size_t> inner;          // the #ifs in it
  bool seen = false;                       // one of the texts has it
};

struct Group {
  std::vector<Branch> branches;
  std::size_t end = 0;    // behind the #endif
  bool open = false;      // a branch does not close what it opens, or closes what it did not open
  bool language = false;  // #ifdef __cplusplus / extern "C" { / #endif, or its end: the code is the same without it
  [[nodiscard]] std::size_t begin() const { return branches.front().line; }
};

// "defined(A)", "defined A" and "A" are one condition, and so are "!A" and its opposite.
Condition condition(std::string_view word, std::string_view rest) {
  if (word == "else") return {};
  static const std::regex comment(R"(/\*.*?\*/|//.*)"), defined(R"(\bdefined\s*(\(\s*(\w+)\s*\)|(\w+)))"), blank(R"([\s\\]+)");
  auto s = std::regex_replace(std::string(rest), comment, " ");
  s = std::regex_replace(std::regex_replace(s, defined, "$2$3"), blank, "");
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

  // The first text is the whole code with one branch of each such #if. The others have what it left out, each only the definitions around it: a
  // large file is not read again for every branch.
  std::vector<std::string> texts() {
    if (std::ranges::all_of(open_, [&](std::size_t g) { return groups_[g].language; })) return {};
    auto ground = text(0, code_.size(), {}, false);
    if (!closed(ground)) return {};
    took();
    std::vector<std::vector<std::string>> parts;  // of each place
    const auto places = places_of(ground);
    std::size_t most = 0;
    for (const auto& [from, to] : places) most = std::max(most, parts.emplace_back(parts_of(from, to)).size());
    std::string blanks(code_);
    blank(blanks, 0, blanks.size());
    std::vector<std::string> out{std::move(ground)};
    for (std::size_t n = 0; n < most; ++n) {
      auto& next = out.emplace_back(blanks);
      for (std::size_t i = 0; i < places.size(); ++i) {
        if (n < parts[i].size()) next.replace(places[i].first, parts[i][n].size(), parts[i][n]);
      }
    }
    return out;
  }

  [[nodiscard]] std::vector<Conditional> conditionals() const {
    std::vector<Conditional> out;
    for (const auto& g : groups_) {
      if (!g.open || g.language) continue;
      Conditional c{line_of(g.begin()), line_of(g.end), {}};
      for (const auto& b : g.branches) c.lines += (b.when.holds ? " " : " !") + b.when.name;
      out.push_back(std::move(c));
    }
    return out;
  }

 private:
  using Path = std::vector<std::pair<std::size_t, std::size_t>>;  // an #if and the branch of it, from the outside to the inside
  using Span = std::pair<std::size_t, std::size_t>;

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
  }

  void end(Group& g, const Token& t) const {
    g.end = t.to;
    if (!g.branches.back().when.name.empty()) g.branches.push_back({{}, t.from, t.from, t.from});  // none of them
    g.open = std::ranges::any_of(g.branches, [](const Branch& b) { return b.depth != 0 || b.low < 0; });
    if (!g.open || g.branches.size() != 2 || g.branches[0].when.name != "__cplusplus" || g.branches[1].from != g.branches[1].to) return;
    Tokens in(code_.substr(0, g.branches[0].to));
    in.go(g.branches[0].from);
    std::string kinds;
    for (Token x = in.next(); x.kind != 0; x = in.next()) kinds += x.kind;
    g.language = kinds == "ws{" || kinds == "}";
  }

  static void brace(Branch& b, int n) {
    b.depth += n;
    b.low = std::min(b.low, b.depth);
  }
  static void brace(Branch& b, const Branch& inner) {
    b.low = std::min(b.low, b.depth + inner.low);
    b.depth += inner.depth;
  }

  [[nodiscard]] int line_of(std::size_t at) const { return static_cast<int>(std::ranges::count(code_.substr(0, at), '\n')) + 1; }

  // Every brace has its other one.
  static bool closed(std::string_view text) {
    Tokens in(text);
    int depth = 0;
    for (Token t = in.next(); t.kind != 0 && depth >= 0; t = in.next()) depth += t.kind == '{' ? 1 : t.kind == '}' ? -1 : 0;
    return depth == 0;
  }

  // The definitions that hold such an #if with a branch that is still to be read.
  [[nodiscard]] std::vector<Span> places_of(std::string_view ground) const {
    std::vector<Span> ends;  // behind a ";" or "}" in no braces, and behind what may go on after the "}": typedef struct { ... } Ring;
    Tokens in(ground);
    int depth = 0;
    for (Token t = in.next(); t.kind != 0; t = in.next()) {
      if (t.kind == '{') ++depth;
      if (t.kind == '}') --depth;
      if (depth != 0 || (t.kind != ';' && t.kind != '}')) continue;
      if (!ends.empty() && ends.back().second == 0) ends.back().second = t.to;
      ends.emplace_back(t.to, t.kind == ';' ? t.to : 0);
    }
    std::vector<Span> out;
    for (const auto g : open_) {
      if (groups_[g].language || !first_unseen({g})) continue;
      const auto before = std::ranges::upper_bound(ends, groups_[g].begin(), {}, &Span::first);
      const auto after = std::ranges::lower_bound(ends, groups_[g].end, {}, &Span::first);
      const auto from = before == ends.begin() ? 0 : std::prev(before)->first;
      const auto to = after == ends.end() || after->second == 0 ? code_.size() : after->second;
      if (!out.empty() && from < out.back().second) out.back().second = std::max(out.back().second, to);
      else out.emplace_back(from, to);
    }
    return out;
  }

  // The code of one place, once for each branch the text before did not have; with as many new ones at a time as go together.
  std::vector<std::string> parts_of(std::size_t from, std::size_t to) {
    std::vector<std::size_t> here;
    std::ranges::copy_if(open_, std::back_inserter(here), [&](std::size_t g) { return groups_[g].begin() >= from && groups_[g].end <= to; });
    std::vector<std::string> out;
    while (out.size() < kMaxWays) {
      const auto wanted = first_unseen(here);
      if (!wanted) break;
      for (const bool others : {true, false}) {
        auto part = text(from, to, *wanted, others);
        if (!closed(part)) continue;
        took();
        out.push_back(std::move(part));
        break;
      }
      groups_[wanted->back().first].branches[wanted->back().second].seen = true;  // or never: no text with it closes its braces
    }
    return out;
  }

  // The code from `from` to `to` with the branches `wanted` leads to; `news`: of the other #ifs too a branch that was not read yet.
  std::string text(std::size_t from, std::size_t to, const Path& wanted, bool news) {
    truth_ = {{"0", false}, {"1", true}};
    taken_.clear();
    for (const auto& [g, b] : wanted) choose(groups_[g], b);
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
        if (open && x.when.name == (x.when.holds ? "0" : "1")) continue;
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
    if (at == may.end()) at = first([](const Branch& b) { return b.depth == 0 && b.low == 0; });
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
  Path taken_;  // in the last text
};

void add(std::vector<std::string>& to, const std::vector<std::string>& more, bool sorted) {
  for (const auto& x : more) {
    if (std::ranges::find(to, x) == to.end()) to.push_back(x);
  }
  if (sorted) std::ranges::sort(to);
}

// A definition and what its hash is made of.
struct Joined {
  DefFact fact;
  std::vector<std::string> hashes;
  int way = 0;        // the last text it was in
  bool whole = true;  // in one of them the parser followed all of it
};

std::string one_hash(const std::vector<std::string>& of) {
  return of.empty() ? std::string() : of.size() == 1 ? of.front() : base::xxh3_hex(base::join(of, "\n"));
}

bool meet(const DefFact& a, int from, int to) { return a.from <= to && from <= a.to; }

}  // namespace

std::vector<std::string> ways_through(std::string_view code, std::vector<Conditional>& open) {
  Ways ways(code);
  open = ways.conditionals();
  return ways.texts();
}

FileFacts joined(std::vector<Parsed> ways, const std::vector<Conditional>& open, FileFacts before) {
  FileFacts out;
  std::vector<Joined> defs;
  std::map<std::string, std::vector<std::size_t>, std::less<>> by_name;
  std::vector<std::string> rest;
  const auto put = [&](DefFact d, int way, bool whole) {
    by_name[d.kind + " " + d.name].push_back(defs.size());
    auto hash = d.hash;
    defs.push_back({std::move(d), {std::move(hash)}, way, whole});
  };
  const auto same = [&](const DefFact& d, int way) -> Joined* {
    const auto it = by_name.find(d.kind + " " + d.name);
    if (it == by_name.end()) return nullptr;
    const auto at = std::ranges::find_if(it->second, [&](std::size_t i) { return defs[i].way != way && meet(defs[i].fact, d.from, d.to); });
    return at == it->second.end() ? nullptr : &defs[*at];
  };
  int way = 0;
  for (auto& [w, broken] : ways) {
    ++way;
    for (auto& d : w.defs) {
      const bool whole = std::ranges::none_of(broken, [&](const std::pair<int, int>& x) { return d.from <= x.first && x.second <= d.to; });
      auto* j = same(d, way);
      if (j == nullptr) {
        put(std::move(d), way, whole);
        continue;
      }
      auto& f = j->fact;
      if (whole || !j->whole) {  // where the parser lost its way the end of a function is a guess
        f.from = j->whole == whole ? std::min(f.from, d.from) : d.from;
        f.to = j->whole == whole ? std::max(f.to, d.to) : d.to;
      }
      j->way = way;
      j->whole = j->whole || whole;
      f.hidden = f.hidden && d.hidden;
      add(j->hashes, {d.hash}, false);
      add(f.calls, d.calls, true);
      add(f.uses, d.uses, true);
      add(f.also, d.also, false);
      add(f.flows, d.flows, true);
      add(f.writes, d.writes, true);
    }
    if (!w.rest.empty()) add(rest, {w.rest}, false);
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
  for (auto& d : before.defs) {
    if (known(d.from) || known(d.to) || same(d, 0) != nullptr) continue;
    if (d.kind == "function") {
      for (auto& j : defs) {  // no function holds another: this one went on past its end
        if (!j.whole && j.fact.kind == "function" && j.fact.from < d.from && d.from <= j.fact.to) j.fact.to = d.from - 1;
      }
    }
    put(std::move(d), 0, false);
  }
  for (const auto& c : open) {
    bool inside = false;
    for (auto& j : defs) {
      if (!meet(j.fact, c.from, c.to)) continue;
      j.hashes.push_back(c.lines);
      inside = true;
    }
    if (!inside) rest.push_back(c.lines);
  }
  for (auto& j : defs) {
    j.fact.hash = one_hash(j.hashes);
    out.defs.push_back(std::move(j.fact));
  }
  out.rest = one_hash(rest);
  // A symbol or a call several texts have is one; two in one text are two.
  std::set<std::tuple<std::string, std::string, int, std::string, std::string>> had;
  const auto take = [&](FileFacts& from, bool all) {
    auto now = had;
    for (auto& s : from.symbols) {
      std::tuple key(s.kind, s.name, s.line, s.scope, s.signature);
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
  take(before, false);
  std::ranges::stable_sort(out.defs, {}, &DefFact::from);
  std::ranges::stable_sort(out.symbols, {}, &SymbolFact::line);
  std::ranges::stable_sort(out.refs, {}, &RefFact::line);
  return out;
}

}  // namespace kk::analysis
