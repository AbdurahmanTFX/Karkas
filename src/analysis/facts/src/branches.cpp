// Branches of an #if that do not close the braces they open: "#ifdef A\n if (a) {\n#else\n if (b) {\n#endif ... }". The file is gone through
// definition by definition, and for each the settings are looked for with which its braces close: one for the first text, and for every branch
// that one leaves out another.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "branch_code.hpp"
#include "definitions.hpp"

namespace kk::analysis {

namespace {

constexpr std::size_t kMaxParts = 64;    // of one definition
constexpr std::size_t kMaxSteps = 4096;  // choices of one search
constexpr std::size_t kMaxOfAll = 65536;  // of all searches in one definition
constexpr std::size_t kMaxStarts = 4;    // settings that lead to one branch

using Span = std::pair<std::size_t, std::size_t>;
using Path = std::vector<std::pair<std::size_t, std::size_t>>;  // an #if and the branch of it

struct Opener {
  std::size_t from = 0, to = 0;  // its statement with the "{"
  std::int16_t head = 0, line = 0;  // the indents of the two
  bool space = false;            // a namespace or extern "C"
  bool holder = false;           // a type
  bool function = false;
  bool in_if = false;            // it began in an #if
  std::size_t scopes = 0;        // in so many of State::scopes
  Statement said{};
};

// Where the search stands.
struct State {
  std::size_t at = 0;             // the event
  std::vector<Opener> open;
  Truth truth;
  std::vector<Truth> scopes;      // of each branch around that is no choice: what was said before it
  Statement said;                 // begun in an #if that is over
  std::size_t in_ifs = 0;         // in so many that are a choice
  std::size_t begin = 0, end = 0;  // what was gone through since the last place outside of every definition
  std::vector<Opener> around;     // what was open there
  Path taken;                      // since then
  std::vector<Piece> pieces;      // what was gone through, cut where a definition ends, be it in a branch
  std::size_t cut = 0;            // behind the last of them
  std::vector<Opener> around_cut;
  bool goes_on = false;           // a type waits for its ";"
  bool old_head = false;          // int f(a) int a; waits for its "{"
};

struct Goal {
  std::size_t until = 0;   // the event to be passed
  Path with;                // the branches to be taken
  bool indents = true;     // a "}" that begins a line closes what begins with the same indent
  std::size_t news = npos;  // from this event on a branch no text has goes before others
  bool there = false;       // `until` is the place itself
};

struct Part {
  State state;
  std::vector<std::size_t> lost;  // braces that have no other one
};

// A branch of an #if that closes all it opens, with other namespaces around it than the first text has there: it stands on a page.
struct Turn {
  std::size_t leave = 0;     // the event that ends it
  std::vector<Opener> open;  // what the first text has around it
  Part part;
};

// A definition with such an #if in it, or such an #if outside of every definition.
struct Chunk {
  State start;
  Part first;  // as the first text has it
  bool spaces = false;  // it begins or ends a namespace, or may
  std::size_t within = npos;  // it stands in a branch on a page: up to this event its namespaces are right
  std::set<int> names{};      // what its #ifs ask for
  Settings around{{}};        // and what those around it do
};

class Ways {
 public:
  explicit Ways(std::string_view code) : c_(code), groups_(c_.groups), events_(c_.events), code_(code) {}

  std::vector<Way> texts() {
    if (events_.empty()) return as_written();
    for (auto& g : groups_) {
      auto& seen = seen_.emplace_back();
      for (const auto& b : g.branches) seen.push_back(b.empty || b.taken.empty());
    }
    first_text();
    const bool spare = std::ranges::all_of(chunks_, [&](const Chunk& c) { return only_borders(c); });
    std::vector<Way> out{ground()};
    out.front().spare = spare;
    out.front().even = std::ranges::all_of(groups_, [](const Group& g) { return !g.uneven && std::ranges::all_of(g.branches, [](const Branch& b) { return b.depth == 0 && b.low == 0; }); });
    for (std::size_t i = 0; i < chunks_.size(); ++i) others(i);
    for (const auto& p : pages_) out.push_back(page(p));
    return out;
  }

  [[nodiscard]] std::vector<Conditional> conditionals() const {
    std::vector<Conditional> out;
    for (const auto& g : groups_) {
      if (choice(g)) out.emplace_back(static_cast<std::uint32_t>(g.begin()), static_cast<std::uint32_t>(g.end));
    }
    return out;
  }

 private:
  enum class Ends { Choice, Goal, Code, Fault, Turn };

  // ---- going along the code ----

  // Outside of every definition, but maybe in a branch.
  [[nodiscard]] static bool outside(const State& s) { return !s.goes_on && !s.old_head && std::ranges::all_of(s.open, &Opener::space); }

  static void cut(State& s) {
    Piece p{.code = {static_cast<std::uint32_t>(s.cut), static_cast<std::uint32_t>(s.end)}, .open = s.open.size()};
    for (const auto& o : s.around_cut) p.spaces.emplace_back(static_cast<std::uint32_t>(o.from), static_cast<std::uint32_t>(o.to));
    s.pieces.push_back(std::move(p));
    s.cut = s.end;
    s.around_cut = s.open;
  }

  // The place is outside of every definition.
  static void border(State& s, std::size_t at) {
    s.begin = s.end = s.cut = at;
    s.around = s.around_cut = s.open;
    s.taken.clear();
    s.pieces.clear();
  }

  // A statement that began before the #if it goes on behind.
  static Statement joined(const Statement& before, const Statement& now) {
    if (!now.joined || before.from == npos) return now;
    auto out = now;
    out.from = before.from;
    out.indent = before.indent;
    out.words = std::max(before.words, now.words);
    out.named = now.named || (before.named && !now.value);
    out.type = out.type || (before.type && !now.call);
    out.step = out.step || before.step;
    out.lambda = out.lambda || before.lambda;
    out.call = out.call || before.call;
    out.value = out.value || (before.value && !now.type);  // template <class T = int ... > class Ring {
    out.place = now.place != npos ? now.place : before.place;
    out.old_head = out.old_head || before.old_head;
    out.sum = out.sum || before.sum;
    return out;
  }

  // To the next choice, past the goal, or to where the braces cannot be right. `border_at`: is given the last place outside of every definition and
  // every #if, `pieces` what stands before it.
  Ends run(State& s, const Goal& goal, State* border_at = nullptr, std::vector<Piece>* pieces = nullptr) const {
    for (; s.at < events_.size(); ++s.at) {
      const auto& e = events_[s.at];
      if (goal.there && s.at >= goal.until) return outside(s) && s.in_ifs == 0 ? Ends::Goal : Ends::Fault;
      if (pieces != nullptr && turns(s)) return Ends::Turn;
      bool over = false;  // a statement or a definition
      switch (e.kind) {
        case Event::Kind::If: return Ends::Choice;
        case Event::Kind::Said: s.said = joined(s.said, e.said); break;
        case Event::Kind::Jump:
          s.at = groups_[e.group].after - 1;
          s.end = groups_[e.group].end;
          --s.in_ifs;
          over = s.said.from == npos;
          break;
        case Event::Kind::Enter:
          if (chooses(s, !std::ranges::all_of(s.open, &Opener::space))) return Ends::Choice;
          enter(s);
          continue;
        case Event::Kind::Leave:
          if (chosen(s, e.group)) {
            leave(s);
            continue;
          }
          if (std::ranges::any_of(s.open, [&](const Opener& o) { return o.scopes == s.scopes.size(); })) return Ends::Fault;
          said_before(s);
          continue;
        case Event::Kind::Stop:
          s.end = e.to;
          s.goes_on = false;
          if (const auto said = joined(s.said, e.said); s.old_head || outside(s)) s.old_head = said.old_head || (s.old_head && !said.call);
          s.said = {};
          over = !e.in_call;
          break;
        case Event::Kind::Open:
          if (!opens(s, e)) return Ends::Fault;
          over = s.open.back().space;
          break;
        case Event::Kind::Close:
          if (!closes(s, e, goal)) return Ends::Fault;
          over = true;
          break;
      }
      if (!over || !outside(s)) continue;
      cut(s);
      if (s.in_ifs > 0) continue;
      if (s.at + 1 >= goal.until) {
        ++s.at;
        return Ends::Goal;
      }
      if (pieces != nullptr) std::ranges::move(s.pieces, std::back_inserter(*pieces));
      border(s, s.end);
      if (border_at != nullptr) {
        *border_at = s;
        ++border_at->at;
      }
    }
    return std::ranges::all_of(s.open, &Opener::space) ? Ends::Code : Ends::Fault;
  }

  // Here an #if begins that is a choice only in a definition.
  [[nodiscard]] bool chooses(const State& s, bool in_definition) const {
    const auto& e = events_[s.at];
    return e.kind == Event::Kind::Enter && e.branch == 0 && groups_[e.group].uneven && in_definition;
  }
  [[nodiscard]] bool chosen(const State& s, std::size_t group) const {
    return groups_[group].uneven && std::ranges::find(s.taken, group, &Path::value_type::first) != s.taken.end();
  }
  void leave(State& s) const {
    const auto& g = groups_[events_[s.at].group];
    s.at = g.after - 1;
    s.end = g.end;
    --s.in_ifs;
  }

  // Was it one, or would it be: those around it are.
  [[nodiscard]] bool choice(const Group& g) const {
    if (g.open || !g.uneven) return g.open;
    const auto at = static_cast<std::size_t>(&g - groups_.data());
    return chosen_.empty() || chosen_[at] != npos || (g.around != npos && choice(groups_[g.around]));
  }

  // As far as namespaces hang on it.
  [[nodiscard]] bool fits_outside(const Setting& x, const Truth& t) const {
    return std::ranges::all_of(x, [&](const auto& n) { return !asked_outside_[static_cast<std::size_t>(n.first)] || t[static_cast<std::size_t>(n.first)] != (n.second ? 0 : 1); });
  }

  // A branch is over that is no choice.
  static void said_before(State& s) {
    s.truth = std::move(s.scopes.back());
    s.scopes.pop_back();
  }

  void enter(State& s) const {
    const auto& e = events_[s.at];
    const auto& ways = groups_[e.group].branches[e.branch].there;
    auto can = std::ranges::find_if(ways, [&](const Setting& x) { return fits(x, s.truth); });
    if (can == ways.end()) can = std::ranges::find_if(ways, [&](const Setting& x) { return fits_outside(x, s.truth); });
    s.scopes.push_back(s.truth);
    set(can == ways.end() ? ways.front() : *can, s.truth);
  }

  [[nodiscard]] bool opens(State& s, const Event& e) const {
    const auto said = joined(s.said, e.said);
    s.said = {};
    Opener o{.from = said.from, .to = e.to, .head = said.indent, .line = e.indent, .in_if = s.in_ifs > 0, .scopes = s.scopes.size(), .said = said};
    const bool old = s.old_head && said.from == e.from;  // the brace alone: of int f(a) int a;
    if (s.old_head) {
      s.old_head = false;
      if (old) {
        o.from = s.cut;
      } else {  // it was none
        s.end = said.from;
        cut(s);
      }
    }
    s.end = e.to;
    const auto in = std::ranges::find_if_not(s.open, &Opener::space);
    o.space = in == s.open.end() && (said.named || said.linked);
    if (o.space && said.place != npos) o.from = said.place;
    o.holder = said.holder();
    o.function = old || said.function();
    const bool missing = in != s.open.end() && !s.open.back().holder && said.function() && in_its_place(s, said);
    s.open.push_back(o);
    return !missing;
  }

  // A head of a function, in a function: a brace before it is missing if it stands as far left as that one, in another line.
  [[nodiscard]] bool in_its_place(const State& s, const Statement& said) const {
    const auto in = std::ranges::find_if(s.open, [](const Opener& o) { return !o.space && !o.holder; });
    return said.indent <= in->head && code_.substr(in->to, std::max(said.from, in->to) - in->to).find('\n') != npos;
  }

  static bool closes(State& s, const Event& e, const Goal& goal) {
    s.said = {};
    if (s.old_head) {  // it was none
      s.old_head = false;
      cut(s);
    }
    s.end = e.to;
    if (s.open.empty() || s.open.back().scopes < s.scopes.size()) return false;
    const auto o = s.open.back();
    if (goal.indents && e.leads && e.indent != o.head && e.indent != o.line) return false;
    s.open.pop_back();
    using Then = Event::Then;
    const bool word = e.then == Then::Word || e.then == Then::Below;
    if (e.then == Then::Sign) s.said = o.said;
    s.goes_on = !o.space && std::ranges::all_of(s.open, &Opener::space) &&
                (e.then == Then::Sign || e.then == Then::Catch || (word && (o.holder || o.said.needs)) ||
                 ((e.then == Then::Word || e.then == Then::End) && !o.function));
    return true;
  }

  // ---- looking for a way ----

  struct Option {
    std::size_t branch;
    const Setting* setting;
  };

  // The branches that may be taken, the one to be tried first before the others.
  std::vector<Option> options(const State& s, const Goal& goal) const {
    const auto at = events_[s.at].group;
    const auto& g = groups_[at];
    std::vector<std::size_t> order;
    const auto put = [&](const auto& like) {
      for (std::size_t b = 0; b < g.branches.size(); ++b) {
        if (std::ranges::find(order, b) == order.end() && like(b, g.branches[b])) order.push_back(b);
      }
    };
    const auto forced = std::ranges::find(goal.with, at, &Path::value_type::first);
    if (forced != goal.with.end()) {
      order.push_back(forced->second);
    } else {
      if (goal.news <= s.at) put([&](std::size_t b, const Branch&) { return unread(at, b); });
      if (std::ranges::all_of(s.open, &Opener::space)) {
        put([](std::size_t, const Branch& b) { return b.place && !b.macro_place; });
        // The end of a namespace, where one that began in an #if is the last thing open.
        const bool ends = !s.open.empty() && s.open.back().in_if;
        put([&](std::size_t, const Branch& b) { return ends ? b.low < 0 : !b.empty && !b.closes_only && !b.macro_place; });
        put([&](std::size_t, const Branch& b) { return (b.low < 0) == ends; });
      }
      if (!g.one_of) put([](std::size_t, const Branch& b) { return b.depth == 0 && b.low == 0; });
      put([](std::size_t, const Branch&) { return true; });
    }
    std::vector<Option> out;
    for (const auto b : order) {
      const auto& all = g.branches[b].taken;
      const auto is = std::ranges::find_if(all, [&](const Setting& x) { return is_so(x, s.truth); });
      for (const auto& x : all) {
        if (is != all.end() ? &x == &*is : fits(x, s.truth)) out.push_back({b, &x});
      }
    }
    return out;
  }

  void take(State& s, const Option& o) const {
    const auto group = events_[s.at].group;
    set(*o.setting, s.truth);
    s.taken.emplace_back(group, o.branch);
    ++s.in_ifs;
    s.at = groups_[group].branches[o.branch].entry;
  }

  // What the rest of the way hangs on.
  std::vector<std::size_t> key(const State& s) const {
    std::vector<std::size_t> out{s.at, s.said.from, s.in_ifs};
    for (const auto& o : s.open) out.push_back(o.from);
    for (std::size_t i = 0; i < s.truth.size(); ++i) {
      if (s.truth[i] >= 0 && c_.last_use[i] >= s.at) out.push_back(npos - 2 * i - static_cast<std::size_t>(s.truth[i]));
    }
    return out;
  }

  // From `s` past the goal to the next place outside of every definition.
  std::optional<State> search(State s, const Goal& goal) const {
    struct Choice {
      State before;
      std::vector<Option> options;
      std::size_t next = 0;
    };
    std::vector<Choice> choices;
    std::set<std::vector<std::size_t>> had;
    for (std::size_t steps = 0; steps < kMaxSteps && left_ > 0; ++steps, --left_) {
      const auto ends = run(s, goal);
      if (ends == Ends::Goal || ends == Ends::Code) return s;
      if (ends == Ends::Choice && had.insert(key(s)).second) {
        auto may = options(s, goal);
        choices.push_back({std::move(s), std::move(may)});
      }
      while (!choices.empty() && choices.back().next == choices.back().options.size()) choices.pop_back();
      if (choices.empty()) return std::nullopt;
      auto& c = choices.back();
      const auto& option = c.options[c.next++];
      s = c.next == c.options.size() ? std::move(c.before) : c.before;
      take(s, option);
    }
    return std::nullopt;
  }

  // The same where no settings close the braces, a macro holds one of them: up to the "}" that begins its line as far left as the definition
  // does. The braces without another one, by their indents, are left out.
  Part mended(State s, const Goal& goal) const {
    struct Brace {
      std::size_t at;
      bool open, leads;
      std::int16_t head, line;
    };
    std::vector<Brace> braces;
    const auto around = s.open;
    const auto spaces = s.around;
    std::optional<std::int16_t> left;
    const auto begin = s.begin;
    bool done = false, ended = false;  // ended: in an #if that is not over
    auto depth = std::ranges::count_if(s.open, [](const Opener& o) { return !o.space; });
    for (; s.at < events_.size() && !done; ++s.at) {
      const auto& e = events_[s.at];
      if (e.kind == Event::Kind::If || chooses(s, depth > 0)) {
        const auto may = options(s, goal);
        static const Setting nothing;
        take(s, may.empty() ? Option{groups_[e.group].branches.size() - 1, &nothing} : may.front());
        --s.at;
      } else if (e.kind == Event::Kind::Jump) {
        s.at = groups_[e.group].after - 1;
        s.end = groups_[e.group].end;
        --s.in_ifs;
        done = ended && s.in_ifs == 0 && s.at + 1 >= goal.until;
      } else if (e.kind == Event::Kind::Said) {
        s.said = joined(s.said, e.said);
      } else if (e.kind == Event::Kind::Enter) {
        enter(s);
      } else if (e.kind == Event::Kind::Leave) {
        if (chosen(s, e.group)) leave(s);
        else if (!s.scopes.empty()) said_before(s);
      } else {
        const auto said = joined(s.said, e.said);
        const bool past = s.in_ifs == 0 && s.at >= goal.until;
        if (e.kind == Event::Kind::Open && past && left && (said.function() || said.named || said.linked || said.holder()) && said.indent <= *left) break;  // the next one
        s.said = {};
        s.end = e.to;
        ended = false;
        if (e.kind == Event::Kind::Open) {
          braces.push_back({e.from, true, false, said.indent, e.indent});
          if (!left) left = said.indent;
          ++depth;
        } else if (e.kind == Event::Kind::Close) {
          braces.push_back({e.from, false, e.leads, e.indent, e.indent});
          ended = e.leads && (!left || e.indent <= *left);
          done = past && ended;
          --depth;
        } else {
          done = past && !left;
        }
      }
    }
    if (done && s.at < events_.size() && events_[s.at].kind == Event::Kind::Stop && events_[s.at].said.from == events_[s.at].from) s.end = events_[s.at++].to;  // };
    Part out;
    std::vector<Brace> open;
    for (const auto& o : around) open.push_back({npos, true, false, o.head, o.line});
    for (const auto& b : braces) {
      if (b.open) {
        open.push_back(b);
        continue;
      }
      auto own = open.end();
      if (b.leads) {
        const auto same = std::find_if(open.rbegin(), open.rend(), [&](const Brace& o) { return o.head == b.line || o.line == b.line; });
        if (same != open.rend()) own = std::prev(same.base());
      }
      const bool deeper = b.leads && !open.empty() && std::max(open.back().head, open.back().line) < b.line;  // than all that is open
      if (own == open.end() && !open.empty() && !deeper) own = std::prev(open.end());
      if (own == open.end()) {
        out.lost.push_back(b.at);
        continue;
      }
      for (auto i = std::next(own); i != open.end(); ++i) {
        if (i->at != npos) out.lost.push_back(i->at);
      }
      open.erase(own, open.end());
    }
    std::size_t still = 0;  // of what was open before
    for (const auto& b : open) {
      if (b.at == npos) ++still;
      else out.lost.push_back(b.at);
    }
    s.open = around;
    s.open.resize(still);
    s.around = spaces;
    s.begin = begin;
    s.goes_on = s.old_head = false;
    s.in_ifs = 0;
    s.said = {};
    s.cut = begin;
    s.around_cut = spaces;
    s.pieces.clear();
    cut(s);
    out.state = std::move(s);
    return out;
  }

  // ---- the first text ----

  void first_text() {
    State s;
    s.truth.assign(c_.names.count(), -1);
    chosen_.assign(groups_.size(), npos);
    asked_outside_.assign(c_.names.count(), false);
    while (s.at < events_.size()) {
      while (!turns_.empty() && s.at > turns_.back().leave) turn_back(s);
      State start = s;
      const auto ends = run(s, {.until = npos}, &start, &pieces());
      if (ends == Ends::Code) break;
      if (ends == Ends::Turn) {
        comes_back(s) ? turn_back(s) : turn(s);
        continue;
      }
      Goal goal{.until = ends == Ends::Choice ? groups_[events_[s.at].group].after : s.at + 1};
      if (ends == Ends::Fault && s.open.empty() && start.open.empty() && events_[s.at].kind == Event::Kind::Close) {  // one too many
        (turns_.empty() ? lost_ : turns_.back().part.lost).push_back(events_[s.at].from);
        ++s.at;
        cut(s);
        std::ranges::move(s.pieces, std::back_inserter(pieces()));
        border(s, s.end);
        continue;
      }
      for (; start.at < s.at && events_[start.at].kind == Event::Kind::Leave; ++start.at) said_before(start);
      const auto next = ends == Ends::Choice || ends == Ends::Fault ? first_part(start, goal) : Part{};
      for (const auto& [g, b] : next.state.taken) chosen_[g] = b;
      std::ranges::copy(next.lost, std::back_inserter(turns_.empty() ? lost_ : turns_.back().part.lost));
      if (!turns_.empty()) std::ranges::copy(next.state.taken, std::back_inserter(turns_.back().part.state.taken));
      saw(next.state.taken);
      s = next.state;
      if (!next.state.taken.empty()) {
        Chunk c{.start = std::move(start), .first = next};
        if (!turns_.empty()) c.within = turns_.back().leave;
        c.names = names_of(c);
        if (const auto& g = groups_[c.first.state.taken.front().first]; g.around != npos) c.around = path(g.around, g.in).second;
        c.spaces = !same(c.start.open, s.open) || (stands_alone(c) && std::ranges::any_of(groups_[s.taken.front().first].branches, [](const Branch& b) { return b.place || b.low < 0; }));
        if (c.spaces) asks_outside(c);
        chunks_.push_back(std::move(c));
      }
      std::ranges::move(s.pieces, std::back_inserter(pieces()));
      border(s, s.end);
    }
    while (!turns_.empty()) turn_back(s);
    s.end = code_.size();
    cut(s);
    std::ranges::move(s.pieces, std::back_inserter(pieces_));
  }

  std::vector<Piece>& pieces() { return turns_.empty() ? pieces_ : turns_.back().part.state.pieces; }

  // #ifdef A / namespace a { / #else / namespace b { / #endif: what stands in an #ifndef A behind that is in b, whatever the first text has.
  [[nodiscard]] bool turns(const State& s) const {
    if (comes_back(s)) return true;
    const auto& e = events_[s.at];
    if (e.kind != Event::Kind::Enter || s.at == no_turn_ || s.in_ifs > 0 || !outside(s)) return false;
    const auto& branch = groups_[e.group].branches[e.branch];
    if (branch.from == branch.to) return false;
    return std::ranges::none_of(branch.there, [&](const Setting& x) { return fits_outside(x, s.truth); });
  }

  [[nodiscard]] bool comes_back(const State& s) const { return !turns_.empty() && s.at == turns_.back().leave; }

  void turn(State& s) {
    const auto& e = events_[s.at];
    const auto& branch = groups_[e.group].branches[e.branch];
    no_turn_ = s.at;
    const auto settings = path(e.group, e.branch).second;
    if (settings.empty()) return;
    left_ = kMaxOfAll;
    const auto& wanted = *std::ranges::min_element(settings, {}, [&](const Setting& x) { return std::ranges::count_if(x, [&](const auto& n) { return !fits({n}, s.truth); }); });
    std::optional<State> there;
    for (const bool all : {true, false}) {  // all else that was said of namespaces may stay so
      auto with = s.truth;
      for (std::size_t i = 0; i < with.size(); ++i) {
        if (!all || !asked_outside_[i]) with[i] = -1;
      }
      set(wanted, with);
      Setting said, outside;
      for (std::size_t i = 0; i < with.size(); ++i) {
        if (with[i] < 0) continue;
        said.emplace_back(static_cast<int>(i), with[i] == 1);
        if (asked_outside_[i]) outside.push_back(said.back());
      }
      auto& last = turned_[outside];
      const auto from = last ? std::vector{*last} : earlier(chunks_.size(), said);
      for (std::size_t i = 0; i < from.size() && !there; ++i) {
        for (const bool indents : {true, false}) {
          if (!there) there = search(from[i], {.until = s.at, .indents = indents, .there = true});
        }
      }
      if (!there) continue;
      last = there;
      border(*last, there->end);
      break;
    }
    if (!there) return;
    const auto into = [&] {
      s.scopes.push_back(std::exchange(s.truth, there->truth));
      set(wanted, s.truth);
      ++s.at;
    };
    if (same(there->open, s.open)) return into();
    s.end = branch.line;
    cut(s);
    std::ranges::move(s.pieces, std::back_inserter(pieces()));
    auto& now = turns_.emplace_back(Turn{.leave = s.at, .open = s.open});
    while (events_[now.leave].kind != Event::Kind::Leave || events_[now.leave].group != e.group) ++now.leave;
    into();
    s.open = std::move(there->open);
    border(s, branch.from);
    now.part.state.begin = branch.from;
    now.part.state.open = now.part.state.around = s.open;
  }

  void turn_back(State& s) {
    auto done = std::move(turns_.back());
    turns_.pop_back();
    if (s.at == done.leave) {
      const auto& e = events_[s.at];
      s.end = groups_[e.group].branches[e.branch].to;
      cut(s);
      std::ranges::move(s.pieces, std::back_inserter(done.part.state.pieces));
      said_before(s);
      ++s.at;
    }
    done.part.state.end = s.end;
    s.open = std::move(done.open);
    border(s, s.end);
    put(done.part);
  }

  // With what was said so far, or with what was said of namespaces only; then the indents may be wrong.
  Part first_part(const State& start, Goal goal) const {
    left_ = kMaxOfAll;
    auto free = start;
    for (std::size_t i = 0; i < free.truth.size(); ++i) {
      if (!asked_outside_[i]) free.truth[i] = -1;
    }
    for (const bool indents : {true, false}) {
      goal.indents = indents;
      for (const auto* from : {&start, &std::as_const(free)}) {
        if (auto way = search(*from, goal)) return {std::move(*way), {}};
      }
    }
    return mended(start, goal);
  }

  static bool same(const std::vector<Opener>& a, const std::vector<Opener>& b) { return std::ranges::equal(a, b, {}, &Opener::from, &Opener::from); }

  // The namespaces hang on these names.
  void asks_outside(const Chunk& c) {
    for (const auto name : c.names) {
      asked_outside_[static_cast<std::size_t>(name)] = true;
      spaces_by_name_[name].push_back(chunks_.size());
    }
  }

  // What its #ifs ask for.
  std::set<int> names_of(const Chunk& c) const {
    std::set<int> out;
    for (const auto& [g, b] : c.first.state.taken) {
      for (const auto& x : groups_[g].branches) {
        for (const auto& s : x.taken) std::ranges::for_each(s, [&](const auto& n) { out.insert(n.first); });
      }
    }
    return out;
  }

  // Such #ifs only begin and end a namespace: the parser finds its way by itself.
  [[nodiscard]] bool only_borders(const Chunk& c) const {
    return stands_alone(c) && std::ranges::all_of(c.first.state.taken, [&](const auto& x) { return groups_[x.first].border; });
  }
  // It is an #if outside of every definition.
  [[nodiscard]] bool stands_alone(const Chunk& c) const {
    auto at = c.start.at;
    while (events_[at].kind == Event::Kind::Enter || events_[at].kind == Event::Kind::Leave) ++at;
    return !c.first.state.taken.empty() && at == groups_[c.first.state.taken.front().first].at;
  }

  // ---- the other branches ----

  [[nodiscard]] bool unread(std::size_t group, std::size_t branch) const {
    if (!seen_[group][branch]) return true;
    return std::ranges::any_of(groups_[group].branches[branch].inner, [&](std::size_t i) { return unread_in(i); });
  }
  [[nodiscard]] bool unread_in(std::size_t group) const {
    const auto& g = groups_[group];
    if (g.language) return false;
    for (std::size_t b = 0; b < g.branches.size(); ++b) {
      if (choice(g) ? unread(group, b) : std::ranges::any_of(g.branches[b].inner, [&](std::size_t i) { return unread_in(i); })) return true;
    }
    return false;
  }

  void saw(const Path& taken) {
    for (const auto& [g, b] : taken) seen_[g][b] = true;
  }

  // The branches that lead to this one, and what they ask for.
  std::pair<Path, Settings> path(std::size_t group, std::size_t branch) const {
    std::pair<Path, Settings> out{{}, {{}}};
    for (;;) {
      const auto& g = groups_[group];
      out.second = both(g.branches[branch].taken, out.second);
      if (choice(g)) out.first.emplace_back(group, branch);
      if (g.around == npos) return out;
      branch = g.in;
      group = g.around;
    }
  }

  // Of a function whose head stands in the #if: the event that ends its body.
  std::size_t body_end(const Group& g) const {
    int depth = g.branches.front().depth;
    bool begun = depth > 0;
    for (auto i = g.after; i < events_.size(); ++i) {
      const auto& e = events_[i];
      if (e.kind == Event::Kind::If) {
        depth += groups_[e.group].branches.front().depth;
        i = groups_[e.group].after - 1;
      } else if (e.kind == Event::Kind::Open) {
        ++depth;
      } else if (e.kind == Event::Kind::Close) {
        --depth;
      } else {
        continue;
      }
      begun = begun || depth > 0;
      if (begun && depth <= 0) return i;
    }
    return events_.size();
  }

  void others(std::size_t chunk) {
    const auto& c = chunks_[chunk];
    left_ = c.first.lost.empty() ? kMaxOfAll : kMaxSteps;
    std::vector<std::size_t> here;  // the #ifs in it
    for (std::size_t i = 0; i < groups_.size(); ++i) {
      if (choice(groups_[i]) && !groups_[i].language && groups_[i].at >= c.start.at && groups_[i].after <= c.first.state.at) here.push_back(i);
    }
    std::vector<Path> had{c.first.state.taken};
    const auto read = [&](const Path& with, const Settings& settings) {
      const auto part = with_branches(chunk, with, settings);
      if (!part) return;
      saw(part->state.taken);
      had.push_back(part->state.taken);
      put(*part);
    };
    for (const auto g : here) {
      for (std::size_t b = 0; b < groups_[g].branches.size(); ++b) {
        if (seen_[g][b] || had.size() > kMaxParts) continue;
        const auto [with, settings] = path(g, b);
        read(with, settings);
        seen_[g][b] = true;
      }
    }
    // Functions with different names and one body: each is read with every branch in it.
    const auto has = [](const Path& all, const Path& some) {
      return std::ranges::all_of(some, [&](const auto& x) { return std::ranges::find(all, x) != all.end(); });
    };
    std::map<std::size_t, std::vector<bool>> seen;  // what it was before
    for (const auto g : here) {
      std::set<std::string_view> names;
      for (const auto& b : groups_[g].branches) {
        if (!b.head.empty()) names.insert(b.head);
      }
      for (std::size_t b = 0; names.size() > 1 && b < groups_[g].branches.size() && had.size() <= kMaxParts; ++b) {
        if (groups_[g].branches[b].head.empty()) continue;
        const auto [head, of_head] = path(g, b);
        const auto end = body_end(groups_[g]);
        std::vector<std::size_t> in;  // the #ifs in its body, with what it has not been read with
        for (const auto h : here) {
          if (groups_[h].begin() < groups_[g].end || groups_[h].at > end) continue;
          in.push_back(h);
          seen.try_emplace(h, seen_[h]);
          for (std::size_t k = 0; k < groups_[h].branches.size(); ++k) seen_[h][k] = groups_[h].branches[k].empty;
        }
        if (in.empty()) continue;
        for (const auto& w : had) {
          if (has(w, head)) saw(w);
        }
        for (const auto h : in) {
          for (std::size_t k = 0; k < groups_[h].branches.size() && had.size() <= kMaxParts; ++k) {
            if (seen_[h][k]) continue;
            auto [with, settings] = path(h, k);
            with.insert(with.end(), head.begin(), head.end());
            read(with, both(of_head, settings));
            seen_[h][k] = true;
          }
        }
      }
    }
    for (auto& [g, was] : seen) seen_[g] = std::move(was);
  }

  // The definition once more, with these branches.
  std::optional<Part> with_branches(std::size_t chunk, const Path& with, const Settings& settings) const {
    const auto& c = chunks_[chunk];
    std::size_t until = 0;
    for (const auto& [g, b] : with) until = std::max(until, groups_[g].after);
    Goal goal{.until = until, .with = with, .news = c.start.at};
    const auto inside = [&](const State& s) {
      return std::ranges::all_of(with, [&](const auto& x) { return std::ranges::find(s.taken, x) != s.taken.end(); });
    };
    for (const bool indents : {true, false}) {
      goal.indents = indents;
      for (std::size_t i = 0; i < std::min(settings.size(), kMaxStarts); ++i) {
        for (const auto& from : starts(chunk, settings[i])) {
          if (auto way = search(from, goal); way && inside(*way)) return Part{std::move(*way), {}};
        }
      }
    }
    if (settings.empty()) return std::nullopt;  // they never go together
    auto from = c.start;
    from.truth.assign(from.truth.size(), -1);
    set(settings.front(), from.truth);
    goal.until = std::max(goal.until, c.first.lost.empty() ? goal.until : c.first.state.at);
    auto part = mended(std::move(from), goal);
    return inside(part.state) ? std::optional(std::move(part)) : std::nullopt;
  }

  // At the definition, with these settings; `kept`: and with what was said of namespaces.
  State start_at(const Chunk& c, const Setting& with, bool kept) const {
    auto s = c.start;
    const auto say = [&](Truth& t) {
      for (std::size_t i = 0; i < t.size(); ++i) {
        if (!kept || !asked_outside_[i]) t[i] = -1;
      }
      set(with, t);
    };
    say(s.truth);
    std::ranges::for_each(s.scopes, say);
    return s;
  }

  // Where to begin, so that the namespaces around are those of these settings: at the definition itself, or at the first #if that says otherwise.
  std::vector<State> starts(std::size_t chunk, const Setting& with) const {
    std::vector<State> out;
    const auto& c = chunks_[chunk];
    const auto fits_here = [&](const Truth& t) {
      return std::ranges::all_of(with, [&](const auto& x) {
        const auto i = static_cast<std::size_t>(x.first);
        return !asked_outside_[i] || t[i] < 0 || t[i] == (x.second ? 1 : 0);
      });
    };
    const bool fit = fits_here(c.start.truth);
    if (fit) out.push_back(start_at(c, with, true));
    std::ranges::move(earlier(chunk, with), std::back_inserter(out));
    if (!fit) out.push_back(start_at(c, with, true));
    out.push_back(start_at(c, with, false));
    return out;
  }

  // At an #if before this definition that asks for one of these names: the first of those a namespace hangs on, or one of the last few.
  std::vector<State> earlier(std::size_t chunk, const Setting& with) const {
    constexpr std::size_t kTries = 3, kNear = 8;
    const auto here = chunk < chunks_.size() ? chunks_[chunk].start.at : npos - 1;
    const auto good = [&](std::size_t i) { return (chunks_[i].within == npos || chunks_[i].within >= here) && !both(chunks_[i].around, {with}).empty(); };
    std::set<std::size_t> may;
    for (const auto& n : with) {
      const auto it = spaces_by_name_.find(n.first);
      if (it == spaces_by_name_.end()) continue;
      std::size_t found = 0;
      for (const auto i : it->second) {
        if (i >= chunk || found == kTries) break;
        if (good(i)) may.insert(i), ++found;
      }
    }
    for (auto i = chunk > kNear ? chunk - kNear : 0; i < chunk; ++i) {
      if (!good(i)) continue;
      if (std::ranges::any_of(with, [&](const auto& n) { return chunks_[i].names.contains(n.first); })) may.insert(i);
    }
    std::vector<State> out;
    for (const auto i : may) {
      if (out.size() < kTries) out.push_back(start_at(chunks_[i], with, true));
    }
    return out;
  }

  // ---- writing ----

  // Parts in the same namespaces.
  struct Page {
    std::vector<Opener> spaces;
    std::vector<Part> parts;
    std::size_t end = 0;
    bool closed = false;  // nothing may follow: its last part begins or ends a namespace
  };

  void put(const Part& part) {
    const auto& s = part.state;
    const bool spaces = !same(s.around, s.open) || std::ranges::any_of(s.taken, [&](const auto& x) { return groups_[x.first].branches[x.second].place; });
    auto at = std::ranges::find_if(pages_, [&](const Page& p) { return !p.closed && p.end <= s.begin && same(p.spaces, s.around); });
    if (at == pages_.end()) at = pages_.insert(at, Page{.spaces = s.around});
    at->parts.push_back(part);
    at->end = s.end;
    at->closed = spaces;
  }

  // `out` begins at `base` of the code.
  static void blank(std::string& out, std::size_t from, std::size_t to, std::size_t base = 0) {
    for (auto i = std::max(from, base); i < std::min(to, base + out.size()); ++i) {
      if (out[i - base] != '\n') out[i - base] = ' ';
    }
  }

  // Of the #ifs of `out` the branches `of` says.
  void keep(std::string& out, std::size_t base, const std::vector<Piece>& pieces, const auto& of) const {
    const auto end = base + out.size();
    const auto parted = [&](const Group& g) {  // it stands in several of them
      const auto next = std::ranges::upper_bound(pieces, g.begin(), {}, [](const Piece& p) { return p.code.first; });
      return next != pieces.end() && next->code.first < g.end;
    };
    for (std::size_t i = 0; i < groups_.size(); ++i) {
      const auto& g = groups_[i];
      if (g.end <= base || g.begin() >= end) continue;
      if (g.language) {
        blank(out, g.begin(), g.end, base);
      } else if (choice(g)) {
        const auto& b = g.branches[of(i)];
        blank(out, g.begin(), b.from, base);
        blank(out, b.to, g.end, base);
      } else if (g.begin() < base || g.end > end || parted(g)) {  // its #endif is elsewhere
        for (const auto& b : g.branches) blank(out, b.line, b.from, base);
        blank(out, g.branches.back().to, g.end, base);
      }
    }
  }

  // With "}" for the namespaces that have no end in it.
  static Way finished(std::string text, std::vector<Piece> pieces) {
    Way out{.text = std::move(text), .pieces = std::move(pieces)};
    std::size_t most = 0;
    for (const auto& p : out.pieces) most = std::max(most, p.open);
    out.end = out.text.size();
    out.text += "\n" + std::string(most, '}');
    return out;
  }

  // Without the lines for C++ in a header of C.
  std::vector<Way> as_written() const {
    if (std::ranges::none_of(groups_, &Group::language)) return {};
    std::string out(code_);
    for (const auto& g : groups_) {
      if (g.language) blank(out, g.begin(), g.end);
    }
    auto way = finished(std::move(out), {{.code = {0, static_cast<std::uint32_t>(code_.size())}}});
    way.spare = true;
    return {std::move(way)};
  }

  Way ground() {
    std::string out(code_);
    keep(out, 0, pieces_, [&](std::size_t g) { return std::min(chosen_[g], groups_[g].branches.size() - 1); });
    for (const auto at : lost_) out[at] = ' ';
    return finished(std::move(out), std::move(pieces_));
  }

  Way page(const Page& p) const {
    std::string out(code_.substr(0, p.end));
    std::vector<Piece> pieces;
    blank(out, 0, out.size());
    for (const auto& o : p.spaces) {
      std::string head(code_.substr(o.from, o.to - o.from));
      for (const auto& g : groups_) {
        if (!head.contains('#') || g.begin() >= o.to) break;
        if (g.end <= o.from) continue;
        for (const auto& b : g.branches) blank(head, b.line, b.from, o.from);
        blank(head, g.branches.back().to, g.end, o.from);
      }
      out.replace(o.from, head.size(), head);
    }
    for (const auto& part : p.parts) {
      const auto& s = part.state;
      std::string text(code_.substr(s.begin, s.end - s.begin));
      keep(text, s.begin, s.pieces, [&](std::size_t g) {
        const auto at = std::ranges::find(s.taken, g, &Path::value_type::first);
        return at == s.taken.end() ? std::size_t{0} : at->second;
      });
      for (const auto at : part.lost) text[at - s.begin] = ' ';
      out.replace(s.begin, text.size(), text);
      std::ranges::copy(s.pieces, std::back_inserter(pieces));
    }
    return finished(std::move(out), std::move(pieces));
  }

  BranchCode c_;
  std::vector<Group>& groups_;
  const std::vector<Event>& events_;
  std::string_view code_;
  std::vector<std::vector<bool>> seen_;  // of each branch: a text has it
  std::vector<std::size_t> chosen_;      // of each #if: its branch in the first text
  std::vector<std::size_t> lost_;        // braces that one leaves out
  std::vector<Piece> pieces_;            // of the first text
  std::vector<bool> asked_outside_;      // of each name
  std::map<int, std::vector<std::size_t>> spaces_by_name_;  // the definitions or #ifs that begin or end a namespace and ask for it
  std::vector<Turn> turns_;              // one in another
  std::size_t no_turn_ = npos;           // the event that was looked at last
  mutable std::size_t left_ = kMaxOfAll;  // so many choices the searches of this definition still have
  std::map<Setting, std::optional<State>> turned_;  // where the way with these settings came to
  std::vector<Chunk> chunks_;
  std::vector<Page> pages_;
};

}  // namespace

std::vector<Way> ways_through(std::string_view code, std::vector<Conditional>& open) {
  Ways ways(code);
  auto out = ways.texts();
  open = ways.conditionals();
  return out;
}

}  // namespace kk::analysis
