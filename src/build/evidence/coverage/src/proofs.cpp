// What the tests that were run say of the guarantees: which they prove by their name, which still hold after a change.
#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/build/coverage.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/project/model.hpp"

namespace kk::build {

namespace fs = std::filesystem;

namespace {

// Does the test run a function that is evidence of the guarantee? A type or a constant runs in the functions that name it.
bool runs(const TestFacts& t, const guarantees::Assembly& a, std::size_t part, const project::Give& g) {
  const auto e = guarantees::evidence_of(a, part, g);
  return std::ranges::any_of(e.units, [&](std::size_t u) {
    const auto& unit = a.graph->units[u];
    return std::ranges::any_of(t.units, [&](const Covered& c) {
      if (c.block == unit.block && c.unit == unit.name) return true;
      if (unit.kind == "function") return false;
      const auto by = a.graph->find(c.block, c.unit);
      return by && ((c.block == unit.block && a.graph->units[*by].owner() == unit.plain()) || std::ranges::contains(a.graph->out(*by), u, &analysis::UnitEdge::to));
    });
  });
}

// "put.G1", "lib.ring:put.G1" among the words of a name.
std::vector<std::string> refs_in(std::string_view name) {
  std::vector<std::string> out;
  std::string word;
  // "test_put_G1_what_is_put": the last name of "<file>::<class>::<name>".
  auto identifier = [&](std::string_view w) {
    w = w.substr(w.rfind(':') + 1);
    if (w.starts_with("test_")) w.remove_prefix(5);
    for (auto at = w.find('_'); at != std::string_view::npos; at = w.find('_', at + 1)) {
      auto end = at + 2;
      while (end < w.size() && std::isdigit(static_cast<unsigned char>(w[end])) != 0) ++end;
      if (at == 0 || end == at + 2 || (w[at + 1] != 'G' && w[at + 1] != 'g') || (end < w.size() && w[end] != '_')) continue;
      out.push_back(fmt::format("{}.G{}", w.substr(0, at), w.substr(at + 2, end - at - 2)));
      return;
    }
  };
  auto take = [&] {
    while (word.ends_with('.') || word.ends_with(':')) word.pop_back();
    const auto dot = word.rfind(".G");
    const bool number = dot != std::string::npos && dot > 0 && dot + 2 < word.size() &&
                        std::all_of(word.begin() + static_cast<std::ptrdiff_t>(dot) + 2, word.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; });
    if (number) out.push_back(word);
    else identifier(word);
    word.clear();
  };
  for (const char c : name) {
    if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '.' || c == ':' || c == '-') word += c;
    else take();
  }
  take();
  return out;
}

// Where the code of the parts leads, and what their needs name.
class Links {
 public:
  explicit Links(const guarantees::Assembly& a) {
    for (const auto& p : a.parts) next_.push_back(p.uses);
    for (const auto& s : a.support) {
      for (const auto& [part, _] : s.by) next_[s.part].push_back(part);
      const auto [first, last] = a.of(s.need->by);  // by=<block>
      for (auto i = first; i < last; ++i) next_[s.part].push_back(i);
    }
  }
  [[nodiscard]] std::vector<bool> from(std::vector<std::size_t> open) const {
    std::vector<bool> seen(next_.size());
    while (!open.empty()) {
      const auto p = open.back();
      open.pop_back();
      if (seen[p]) continue;
      seen[p] = true;
      open.insert(open.end(), next_[p].begin(), next_[p].end());
    }
    return seen;
  }

 private:
  std::vector<std::vector<std::size_t>> next_;  // by part
};

// The parts whose functions or types stand in the code of a test; a method where its class does.
std::vector<std::size_t> named_in(const TestFacts& t, const guarantees::Assembly& a, const fs::path& root) {
  std::set<std::string, std::less<>> words;
  std::string word;
  for (const auto& piece : code_of(t, root)) {
    for (const char c : piece.text + "\n") {
      if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_') word += c;
      else if (!word.empty()) words.insert(std::exchange(word, {}));
    }
  }
  std::vector<std::size_t> out;
  for (std::size_t u = 0; u < a.graph->units.size(); ++u) {
    const auto& unit = a.graph->units[u];
    const auto owner = unit.owner();
    const auto name = owner.empty() ? unit.plain() : owner;
    if (words.contains(name.substr(name.rfind(':') + 1))) out.push_back(a.of_unit[u]);
  }
  return out;
}

}  // namespace

std::vector<NamedProof> proofs_by_name(const TestMap& map, const guarantees::Assembly& now) {
  std::vector<NamedProof> out;
  for (const auto& t : map.tests) {
    if (!t.passed) continue;
    for (const auto& word : refs_in(t.name)) {
      for (std::size_t p = 0; p < now.parts.size(); ++p) {
        const auto& part = now.parts[p];
        for (const auto* g : part.gives) {
          const auto ref = fmt::format("{}.G{}", part.id(), g->id);
          if ((word == ref || word == fmt::format("{}.G{}", part.name, g->id)) && runs(t, now, p, *g)) out.push_back({ref, t.name});
        }
      }
    }
  }
  return out;
}

std::vector<NamedProof> lost_proofs(const std::vector<std::string>& tests, const guarantees::Assembly& now) {
  const std::set<std::string, std::less<>> known(tests.begin(), tests.end());
  std::vector<NamedProof> out;
  for (const auto& p : now.parts) {
    for (const auto& x : p.card->proofs) {
      if (x.part == p.name && !known.contains(x.test)) out.push_back({fmt::format("{}.G{}", p.id(), x.id), x.test});
    }
  }
  return out;
}

std::vector<std::string> vouched_for(const TestMap& map, const guarantees::Assembly& now, const fs::path& root) {
  const auto old = outdated(map, *now.graph, root);
  const std::set<std::string> asks_again(old.begin(), old.end());
  std::vector<std::string> out;
  for (const auto& b : guarantees::behind(now)) {
    const auto& part = now.parts[b.part];
    for (const auto* g : b.claims) {
      if (g->trust != "test" || g->kill < 0) continue;  // nobody looked yet whether its tests notice mistakes
      const auto e = guarantees::evidence_of(now, b.part, *g);
      if (!e.missing.empty() || !e.outside.empty()) continue;  // it has to name other functions
      int tests = 0;
      const bool all = std::ranges::all_of(part.card->proofs, [&](const project::Proof& x) {
        if (x.part != part.name || x.id != g->id) return true;
        ++tests;
        const auto* t = map.find(x.test);
        return t != nullptr && !asks_again.contains(t->name) && runs(*t, now, b.part, *g);
      });
      if (all && tests > 0) out.push_back(fmt::format("{}.G{}", part.id(), g->id));
    }
  }
  return out;
}

std::vector<HiddenLink> hidden_links(const TestMap& map, const guarantees::Assembly& now, const fs::path& root, int lines) {
  const auto part_of = [&](const Covered& c) -> std::optional<std::size_t> {
    const auto u = now.graph->find(c.block, c.unit);
    return u ? std::optional(now.of_unit[*u]) : std::nullopt;
  };
  std::vector<std::size_t> tests_of(now.parts.size());  // that run it
  for (const auto& t : map.tests) {
    std::set<std::size_t> here;
    for (const auto& c : t.units) {
      if (const auto p = part_of(c)) here.insert(*p);
    }
    for (const auto p : here) ++tests_of[p];
  }
  std::map<std::string, std::vector<std::pair<std::size_t, std::string>>> of;  // test → the parts and guarantees it proves, each once
  const auto prove = [&](std::size_t p, const std::string& ref, const std::string& test) {
    auto& list = of[test];
    if (std::ranges::none_of(list, [&](const auto& x) { return x.second == ref; })) list.emplace_back(p, ref);
  };
  for (std::size_t p = 0; p < now.parts.size(); ++p) {
    for (const auto& x : now.parts[p].card->proofs) {
      if (x.part == now.parts[p].name) prove(p, fmt::format("{}.G{}", now.parts[p].id(), x.id), x.test);
    }
  }
  for (const auto& x : proofs_by_name(map, now)) {
    if (const auto p = now.find(x.ref.substr(0, x.ref.rfind('.')))) prove(*p, x.ref, x.test);
  }

  const Links links(now);
  std::map<std::pair<std::string, std::string>, std::vector<std::string>> found;
  for (const auto& [name, guarantees] : of) {
    const auto* t = map.find(name);
    if (t == nullptr || !t->passed || !is_current(*t, *now.graph, root)) continue;
    std::map<std::size_t, int> ran;
    for (const auto& c : t->units) {
      if (const auto p = part_of(c)) ran[*p] += c.lines;
    }
    auto roots = named_in(*t, now, root);
    for (const auto& [p, _] : ran) {
      if (now.parts[p].card->kind == project::BlockKind::Entry) roots.push_back(p);
    }
    for (const auto& [p, ref] : guarantees) {
      auto from = roots;
      from.push_back(p);
      const auto reached = links.from(from);
      for (const auto& [q, n] : ran) {
        if (reached[q] || n < lines || (map.tests.size() > 1 && tests_of[q] == map.tests.size())) continue;
        found[{ref, now.parts[q].declared ? now.parts[q].id() : now.parts[q].block}].push_back(name);
      }
    }
  }
  std::vector<HiddenLink> out;
  for (auto& [at, tests] : found) out.push_back({at.first, at.second, std::move(tests)});
  return out;
}

std::string to_text(const std::vector<HiddenLink>& links) {
  constexpr std::size_t kMost = 20, kTests = 3;
  if (links.empty()) return {};
  std::string out = "hidden links? a test of the guarantee runs the part, and nothing it calls, needs or the test names leads there\n";
  for (std::size_t i = 0; i < std::min(kMost, links.size()); ++i) {
    auto tests = links[i].tests;
    const auto more = tests.size() > kTests ? tests.size() - kTests : 0;
    tests.resize(tests.size() - more);
    out += fmt::format("  {} -> {}: {}{}\n", links[i].ref, links[i].part, base::join(tests, ", "), more > 0 ? fmt::format(" and {} more", more) : "");
  }
  if (links.size() > kMost) out += fmt::format("  ... {} more\n", links.size() - kMost);
  return out;
}

}  // namespace kk::build
