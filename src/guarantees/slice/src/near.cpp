#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/words.hpp"
#include "source.hpp"

namespace kk::guarantees {

namespace {

// "buildFseTables" and "build_fse_table" are the same three words.
std::set<std::string> spoken_in(std::string_view text) {
  std::set<std::string> out;
  std::string word;
  auto end = [&] {
    if (word.size() > 3 && word.ends_with('s') && !word.ends_with("ss")) word.pop_back();
    if (!word.empty()) out.insert(word);
    word.clear();
  };
  char before = ' ';
  for (const char c : text) {
    const auto u = static_cast<unsigned char>(c);
    if (std::isalnum(u) == 0) {
      end();
    } else {
      if (std::isupper(u) != 0 && std::islower(static_cast<unsigned char>(before)) != 0) end();
      word += static_cast<char>(std::tolower(u));
    }
    before = c;
  }
  end();
  return out;
}

}  // namespace

std::string words_near(const Assembly& a, std::size_t part) {
  const auto& words = a.schema->words;
  std::vector<std::string> open;
  auto say = [&](const project::Claim& c) { open.insert(open.end(), c.args.begin(), c.args.end()); };
  auto formula = [&](const PartNode& p) {
    for (const auto* g : p.gives) say(g->claim);
    for (const auto* n : p.needs) say(n->claim);
  };
  const auto& p = a.parts[part];
  formula(p);
  for (const auto k : p.uses) formula(a.parts[k]);
  for (const auto k : p.used_by) formula(a.parts[k]);
  Source source(a);
  const auto spoken = spoken_in(source.code(p.units));
  for (const auto& w : words.own().words) {
    bool all = true;
    for (const auto& s : spoken_in(w.name)) all = all && spoken.contains(s);
    if (all) open.push_back(w.name);
  }
  std::set<std::string> near;
  while (!open.empty()) {
    const auto* w = words.find(open.back());
    open.pop_back();
    if (w == nullptr || !near.insert(w->name).second) continue;
    open.insert(open.end(), w->is.begin(), w->is.end());
    open.insert(open.end(), w->of.begin(), w->of.end());
  }

  project::Dictionary told;
  std::vector<std::string> others;
  for (const auto& w : words.own().words) {
    if (w.condition || near.contains(w.name)) told.words.push_back(w);
    else others.push_back(w.name);
  }
  told.areas = words.own().areas;
  for (auto& w : told.words) w.trivia = {};
  for (auto& x : told.areas) x.trivia = {};
  std::string out = project::write_words(told);
  out.erase(0, out.find('\n') + 1);  // the @words line
  std::ranges::sort(others);
  if (!others.empty()) out += "other types: " + base::join(others, ", ") + "\n";
  return out.empty() ? "(the dictionary has no word yet)\n" : out;
}

std::string predicates_text(const project::Words& words) {
  std::string out;
  for (const auto* p : words.predicates()) out += fmt::format("  {} {}\n", p->signature(), base::quote(p->desc));
  return out;
}

std::string words_of(const project::Words& words, const std::vector<const project::Claim*>& claims, bool predicates) {
  std::set<std::string> told;
  std::string out;
  auto say = [&](const std::string& name, const std::string& shown, const std::string& what) {
    if (told.insert(name).second && !what.empty()) out += fmt::format("{}: {}\n", shown, what);
  };
  for (const auto* c : claims) {
    if (const auto* p = predicates ? words.predicate(c->pred) : nullptr) say(p->name, p->signature(), p->desc);
    for (const auto& a : c->args) {
      if (const auto* w = words.find(a)) say(a, a, w->desc);
    }
    for (const auto& a : c->when) {
      if (const auto* w = words.find(a)) say(a, "@" + a, w->desc);
    }
  }
  return out;
}

}  // namespace kk::guarantees
