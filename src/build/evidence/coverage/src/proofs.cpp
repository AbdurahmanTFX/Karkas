// What the tests that were run say of the guarantees: which they prove by their name, which still hold after a change.
#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kk/build/coverage.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/project/model.hpp"

namespace kk::build {

namespace fs = std::filesystem;

namespace {

// Does the test run a function that is evidence of the guarantee?
bool runs(const TestFacts& t, const guarantees::Assembly& a, std::size_t part, const project::Give& g) {
  const auto e = guarantees::evidence_of(a, part, g);
  return std::ranges::any_of(e.units, [&](std::size_t u) {
    const auto& unit = a.graph->units[u];
    return std::ranges::any_of(t.units, [&](const Covered& c) { return c.block == unit.block && c.unit == unit.name; });
  });
}

// "put.G1", "lib.ring:put.G1" among the words of a name.
std::vector<std::string> refs_in(std::string_view name) {
  std::vector<std::string> out;
  std::string word;
  auto take = [&] {
    while (word.ends_with('.') || word.ends_with(':')) word.pop_back();
    const auto dot = word.rfind(".G");
    const bool number = dot != std::string::npos && dot > 0 && dot + 2 < word.size() &&
                        std::all_of(word.begin() + static_cast<std::ptrdiff_t>(dot) + 2, word.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; });
    if (number) out.push_back(word);
    word.clear();
  };
  for (const char c : name) {
    if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '.' || c == ':' || c == '-') word += c;
    else take();
  }
  take();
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

}  // namespace kk::build
