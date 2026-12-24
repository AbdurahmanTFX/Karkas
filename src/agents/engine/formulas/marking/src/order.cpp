#include "order.hpp"

#include <algorithm>
#include <cstddef>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

#include "kk/guarantees/assembly.hpp"

namespace kk::agents {

std::vector<std::vector<std::size_t>> waves_of(const guarantees::Assembly& a, std::set<std::size_t> chosen) {
  std::vector<std::vector<std::size_t>> waves;
  while (!chosen.empty()) {
    std::vector<std::size_t> free;
    std::size_t least = a.parts.size() + 1, best = *chosen.begin();
    for (const auto i : chosen) {
      const auto waits = static_cast<std::size_t>(std::ranges::count_if(a.parts[i].uses, [&](std::size_t k) { return chosen.contains(k); }));
      if (waits == 0) free.push_back(i);
      if (waits < least) std::tie(least, best) = std::pair(waits, i);
    }
    if (free.empty()) free.push_back(best);
    for (const auto i : free) chosen.erase(i);
    waves.push_back(std::move(free));
  }
  return waves;
}

}  // namespace kk::agents
