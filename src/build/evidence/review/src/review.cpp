#include "kk/build/review.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/text.hpp"
#include "kk/build/coverage.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/model.hpp"

namespace kk::build {

namespace fs = std::filesystem;
using guarantees::Assembly;
using Name = std::pair<std::string, std::string>;  // block, function

namespace {

struct Said {
  std::size_t part = 0;
  const project::Give* give = nullptr;
  [[nodiscard]] std::string claim() const { return give->claim.str() + (give->inner ? " (inside)" : ""); }
};

std::map<std::string, Said> said_by(const Assembly& a) {
  std::map<std::string, Said> out;
  for (std::size_t p = 0; p < a.parts.size(); ++p) {
    for (const auto* g : a.parts[p].gives) out[fmt::format("{}.G{}", a.parts[p].id(), g->id)] = {p, g};
  }
  return out;
}

// Functions, types and constants of `after` whose code `before` does not have under that name.
std::set<std::size_t> changed_units(const Assembly& before, const Assembly& after) {
  std::set<std::pair<Name, std::string>> had;
  for (const auto& u : before.graph->units) had.insert({{u.block, u.name}, u.hash});
  std::set<std::size_t> out;
  for (std::size_t i = 0; i < after.graph->units.size(); ++i) {
    const auto& u = after.graph->units[i];
    if (!had.contains({{u.block, u.name}, u.hash})) out.insert(i);
  }
  return out;
}

int order_of(char sign) { return sign == '-' ? 0 : sign == '~' ? 1 : sign == '!' ? 2 : 3; }

class Reading {
 public:
  Reading(const Assembly& before, const Assembly& after, const TestMap& map, const fs::path& root)
      : before_(before), after_(after), map_(map), root_(root), had_(said_by(before)), has_(said_by(after)), changed_(changed_units(before, after)) {}

  Review read() {
    r_.formulas = !had_.empty() || !has_.empty();
    r_.measured = !map_.tests.empty();
    r_.functions = static_cast<int>(changed_.size());
    tests();
    if (!r_.formulas) return std::move(r_);
    compare();
    code();
    auto d = guarantees::delta_of(before_, after_);
    r_.open = std::move(d.open);
    r_.shaken = std::move(d.shaken);
    r_.scopes = std::move(d.scopes);
    std::ranges::stable_sort(r_.lines, {}, [](const Review::Line& l) { return std::tuple(order_of(l.sign), l.ref); });
    words();
    return std::move(r_);
  }

 private:
  [[nodiscard]] char state_of(const TestFacts* t) const {
    if (t == nullptr || !is_current(*t, *after_.graph, root_)) return '?';
    return t->passed ? '+' : '-';
  }

  Review::Line line(char sign, const std::string& ref) const {
    Review::Line l;
    l.sign = sign;
    l.ref = ref;
    const auto had = had_.find(ref), has = has_.find(ref);
    if (had != had_.end() && sign != '!') l.before = had->second.claim();
    if (has != has_.end()) l.after = has->second.claim();
    const auto& a = has != has_.end() ? after_ : before_;
    const auto& s = has != has_.end() ? has->second : had->second;
    l.trust = s.give->trust;
    l.kill = s.give->kill;
    if (has != has_.end()) {
      for (const auto& p : a.parts[s.part].card->proofs) {
        if (p.part == a.parts[s.part].name && p.id == s.give->id) l.tests.push_back({p.test, state_of(map_.find(p.test))});
      }
    }
    for (const auto& need : a.support) {
      if (std::ranges::any_of(need.by, [&](const auto& by) { return by.second == s.give; })) l.relied.push_back(a.parts[need.part].id() + fmt::format(".A{}", need.need->id));
    }
    return l;
  }

  void compare() {
    for (const auto& [ref, was] : had_) {
      const auto now = has_.find(ref);
      if (now == has_.end()) {
        r_.lines.push_back(line('-', ref));
      } else if (now->second.claim() != was.claim()) {
        r_.lines.push_back(line('~', ref));
      } else if (now->second.give->trust != was.give->trust) {
        r_.trust.push_back({ref, was.claim(), was.give->trust, now->second.give->trust});
      }
    }
    for (const auto& [ref, _] : has_) {
      if (!had_.contains(ref)) r_.lines.push_back(line('+', ref));
    }
  }

  // Parts whose code changed: which of their guarantees nobody confirmed, which say nothing.
  void code() {
    std::set<std::size_t> parts;
    for (const auto u : changed_) parts.insert(after_.of_unit[u]);
    r_.parts = static_cast<int>(parts.size());
    std::set<std::string> told;
    for (const auto& l : r_.lines) told.insert(l.ref);
    for (const auto& b : guarantees::behind(after_)) {
      if (!parts.contains(b.part)) continue;  // it was behind before
      const auto id = after_.parts[b.part].id();
      if (b.rest) r_.beside.push_back(id);
      for (const auto* g : b.claims) {
        const auto ref = fmt::format("{}.G{}", id, g->id);
        if (!told.contains(ref)) r_.lines.push_back(line('!', ref));
      }
    }
    for (const auto p : parts) {
      if (after_.parts[p].gives.empty()) r_.silent.push_back(after_.parts[p].id());
    }
  }

  void tests() {
    std::set<Name> names;
    for (const auto u : changed_) names.insert({after_.graph->units[u].block, after_.graph->units[u].name});
    // What is gone was run too.
    for (const auto& u : before_.graph->units) {
      if (!after_.graph->find(u.block, u.name)) names.insert({u.block, u.name});
    }
    // A constant or a type runs in the functions made with it.
    std::map<Name, bool> known;
    auto touched = [&](const Covered& c) {
      const Name name{c.block, c.unit};
      if (names.contains(name)) return true;
      const auto [it, fresh] = known.emplace(name, false);
      if (const auto u = fresh ? after_.graph->find(c.block, c.unit) : std::nullopt) {
        it->second = std::ranges::any_of(after_.graph->made_with(*u), [&](std::size_t x) { return changed_.contains(x); });
      }
      return it->second;
    };
    for (const auto& t : map_.tests) {
      if (std::ranges::none_of(t.units, touched) && std::ranges::none_of(t.loaded, touched)) continue;
      ++r_.tests;
      const auto state = state_of(&t);
      if (state == '-') r_.failing.push_back(t.name);
      if (state == '?') r_.old.push_back(t.name);
    }
    std::ranges::sort(r_.failing);
    std::ranges::sort(r_.old);
  }

  void words() {
    std::vector<const project::Claim*> claims;
    for (const auto& l : r_.lines) {
      if (const auto it = has_.find(l.ref); it != has_.end()) claims.push_back(&it->second.give->claim);
      if (const auto it = had_.find(l.ref); it != had_.end() && l.sign != '!') claims.push_back(&it->second.give->claim);
    }
    r_.words = base::split(guarantees::words_of(after_.schema->words, claims), '\n');
  }

  const Assembly& before_;
  const Assembly& after_;
  const TestMap& map_;
  const fs::path& root_;
  std::map<std::string, Said> had_, has_;
  std::set<std::size_t> changed_;
  Review r_;
};

// "1 gone, 2 changed, 1 not confirmed, 3 new"
std::string counts(const Review& r) {
  std::vector<std::string> out;
  auto say = [&](char sign, std::string_view what) {
    if (const auto n = std::ranges::count(r.lines, sign, &Review::Line::sign); n > 0) out.push_back(fmt::format("{} {}", n, what));
  };
  say('-', "gone");
  say('~', "changed");
  say('!', "not confirmed");
  say('+', "new");
  return base::join(out, ", ");
}

std::string quoted(const std::vector<std::string>& names, std::size_t most) {
  std::string out;
  for (std::size_t i = 0; i < names.size() && i < most; ++i) out += fmt::format("{}\"{}\"", i == 0 ? "" : ", ", names[i]);
  if (names.size() > most) out += fmt::format(" and {} more", names.size() - most);
  return out;
}

// "2 tests pass and notice 80 % of wrong changes", "fails: ...", "no test"
std::string stands_on(const Review::Line& l) {
  std::vector<std::string> out, failing;
  if (l.trust == "human") out.push_back("confirmed by a human");
  if (l.trust == "requirement") out.push_back("from a document");
  const auto passing = std::ranges::count(l.tests, '+', &Review::Proof::state), late = std::ranges::count(l.tests, '?', &Review::Proof::state);
  for (const auto& t : l.tests) {
    if (t.state == '-') failing.push_back(t.test);
  }
  if (!failing.empty()) out.push_back("fails: " + quoted(failing, 3));
  if (passing > 0) out.push_back(fmt::format("{} {}", passing, passing == 1 ? "test passes" : "tests pass") + (l.kill >= 0 ? fmt::format(" and notice{} {:.0f} % of small wrong changes", passing == 1 ? "s" : "", l.kill * 100) : ""));
  if (late > 0) out.push_back(fmt::format("{} not run on this code", late == 1 ? "a test was" : fmt::format("{} tests were", late)));
  if (l.tests.empty()) out.emplace_back("no test");
  return base::join(out, "; ");
}

// "karkas spec holds fse:table G1 G2 --human", a line for each part with something nobody confirmed yet.
std::vector<std::string> to_confirm(const Review& r) {
  std::map<std::string, std::vector<std::string>> parts;
  for (const auto& l : r.lines) {
    if (l.sign == '-' || (l.trust == "human" && l.sign != '!')) continue;
    const auto dot = l.ref.rfind('.');
    parts[l.ref.substr(0, dot)].push_back(l.ref.substr(dot + 1));
  }
  std::vector<std::string> out;
  for (const auto& [part, ids] : parts) out.push_back(fmt::format("karkas spec holds {} {} --human", part, base::join(ids, " ")));
  return out;
}

// What the tests say of the changed code, a line; "" when no code changed.
std::string tests_line(const Review& r) {
  if (r.functions == 0) return {};
  if (!r.measured) return "it is not known which tests run the changed code: karkas spec tests";
  if (r.tests == 0) return "no test runs the changed code";
  auto out = fmt::format("{} {} the changed code", r.tests, r.tests == 1 ? "test runs" : "tests run");
  if (!r.failing.empty()) out += fmt::format("; {} {}: {}", r.failing.size(), r.failing.size() == 1 ? "fails" : "fail", quoted(r.failing, 5));
  if (!r.old.empty()) out += fmt::format("; {} not run on it yet: karkas spec tests", r.old.size());
  if (r.failing.empty() && r.old.empty()) out += r.tests == 1 ? " and passes" : " and pass";
  return out;
}

bool quiet(const Review& r) { return r.lines.empty() && r.trust.empty() && r.open.empty() && r.beside.empty() && r.silent.empty(); }

// The first `most` lines and how many more there are.
std::string cut(const std::vector<std::string>& lines, std::size_t most, std::string_view before = "  ") {
  std::string out;
  for (std::size_t i = 0; i < lines.size() && i < most; ++i) out += std::string(before) + lines[i] + "\n";
  if (lines.size() > most) out += fmt::format("{}… {} more\n", before, lines.size() - most);
  return out;
}

constexpr std::size_t kMostText = 60, kMostRows = 40, kMostNames = 12;

std::string names(const std::vector<std::string>& all) {
  std::vector<std::string> some(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(std::min(all.size(), kMostNames)));
  return base::join(some, ", ") + (all.size() > kMostNames ? fmt::format(" and {} more", all.size() - kMostNames) : "");
}

std::string code_md(std::string_view s) { return "`" + base::replace_all(base::replace_all(std::string(s), "`", "'"), "|", "\\|") + "`"; }
// Text of the project inside Markdown: no tag, no table cell, no emphasis by accident.
std::string plain_md(std::string_view s) {
  std::string out;
  for (const char c : s) {
    if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (std::string_view("*_`[]\\|").contains(c)) (out += '\\') += c;
    else out += c;
  }
  return out;
}

}  // namespace

Review review_of(const Assembly& before, const Assembly& after, const TestMap& map, const fs::path& root) { return Reading(before, after, map, root).read(); }

std::string to_text(const Review& r) {
  if (!r.formulas) return "the project says no guarantees yet: karkas spec mark writes them\n";
  const auto tests = tests_line(r);
  if (quiet(r)) return "no guarantee changed\n" + (tests.empty() ? std::string() : tests + "\n");
  std::string out = "guarantees: " + (r.lines.empty() ? std::string("none changed") : counts(r)) + "\n";
  std::vector<std::string> lines;
  for (const auto& l : r.lines) {
    std::string s = l.sign == '~' ? fmt::format("~ {} {}  ->  {}", l.ref, l.before, l.after) : fmt::format("{} {} {}", l.sign, l.ref, l.sign == '-' ? l.before : l.after);
    if (l.sign != '-') s += "\n      " + stands_on(l);
    if (!l.relied.empty()) s += "\n      relied on by " + names(l.relied);
    lines.push_back(std::move(s));
  }
  out += cut(lines, kMostText);
  lines.clear();
  for (const auto& o : r.open) lines.push_back(fmt::format("{} needs {}, nobody gives it{}", o.ref, o.claim, o.was.empty() ? "" : " any more (it was " + o.was + ")"));
  if (!lines.empty()) out += "not met:\n" + cut(lines, kMostText);
  if (!r.shaken.empty()) out += "rest on it: " + names(r.shaken) + "\n";
  if (!r.scopes.empty()) out += "say something else to the outside: " + names(r.scopes) + "\n";
  lines.clear();
  for (const auto& t : r.trust) lines.push_back(fmt::format("{} {}: {} -> {}", t.ref, t.claim, t.before, t.after));
  if (!lines.empty()) out += "who stands behind it:\n" + cut(lines, kMostText);
  if (!r.beside.empty()) out += "changed code beside what the guarantees speak of: " + names(r.beside) + "\n";
  if (!r.silent.empty()) out += "changed code without a guarantee: " + names(r.silent) + "\n";
  if (!tests.empty()) out += tests + "\n";
  if (const auto confirm = to_confirm(r); !confirm.empty()) out += "what you checked you confirm with\n" + cut(confirm, kMostNames);
  return out;
}

std::string to_markdown(const Review& r) {
  if (!r.formulas) return {};
  const auto tests = tests_line(r);
  std::string out = "### Guarantees: " + (r.lines.empty() ? std::string(quiet(r) ? "nothing changed" : "none changed") : counts(r)) + "\n";
  if (!r.lines.empty()) {
    out += "\n| | guarantee | what it says | stands on | relied on by |\n|---|---|---|---|---|\n";
    static const std::map<char, std::string_view> kSigns = {{'-', "gone"}, {'~', "changed"}, {'!', "not confirmed"}, {'+', "new"}};
    for (std::size_t i = 0; i < r.lines.size() && i < kMostRows; ++i) {
      const auto& l = r.lines[i];
      const auto says = l.sign == '~' ? code_md(l.before) + " → " + code_md(l.after) : l.sign == '-' ? "~~" + code_md(l.before) + "~~" : code_md(l.after);
      std::vector<std::string> relied;
      for (std::size_t k = 0; k < l.relied.size() && k < 4; ++k) relied.push_back(code_md(l.relied[k]));
      if (l.relied.size() > 4) relied.push_back(fmt::format("{} more", l.relied.size() - 4));
      out += fmt::format("| {} | {} | {} | {} | {} |\n", kSigns.at(l.sign), code_md(l.ref), says, l.sign == '-' ? "" : plain_md(stands_on(l)), base::join(relied, ", "));
    }
    if (r.lines.size() > kMostRows) out += fmt::format("\n… {} more\n", r.lines.size() - kMostRows);
  }
  std::vector<std::string> lines;
  for (const auto& o : r.open) lines.push_back(fmt::format("**not met**: {} needs {}, nobody gives it{}", code_md(o.ref), code_md(o.claim), o.was.empty() ? "" : " any more (it was " + code_md(o.was) + ")"));
  if (!r.shaken.empty()) lines.push_back("rest on it: " + plain_md(names(r.shaken)));
  if (!r.scopes.empty()) lines.push_back("say something else to the outside: " + plain_md(names(r.scopes)));
  for (const auto& t : r.trust) lines.push_back(fmt::format("{} {}: {} → {}", code_md(t.ref), code_md(t.claim), t.before, t.after));
  if (!r.beside.empty()) lines.push_back("changed code beside what the guarantees speak of: " + plain_md(names(r.beside)));
  if (!r.silent.empty()) lines.push_back("changed code without a guarantee: " + plain_md(names(r.silent)));
  if (!tests.empty()) lines.push_back(plain_md(tests));
  if (!lines.empty()) out += "\n" + cut(lines, kMostRows, "- ");
  if (!r.words.empty()) {
    out += "\n<details><summary>What the words mean</summary>\n\n";
    std::vector<std::string> words;
    for (const auto& w : r.words) words.push_back(plain_md(w));
    out += cut(words, kMostRows, "- ") + "\n</details>\n";
  }
  if (const auto confirm = to_confirm(r); !confirm.empty()) out += "\n<details><summary>Confirm what you checked</summary>\n\n```\n" + cut(confirm, kMostRows, "") + "```\n</details>\n";
  return out;
}

}  // namespace kk::build
