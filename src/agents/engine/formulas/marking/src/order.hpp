#pragma once
// The order in which the parts are asked about.
#include <cstddef>
#include <set>
#include <vector>

#include "kk/guarantees/assembly.hpp"

namespace kk::agents {

// Somebody said what it guarantees or relies on.
inline bool has_formula(const guarantees::PartNode& p) { return !p.gives.empty() || !p.needs.empty(); }
// Those a part uses come before it, parts that do not wait for each other together; in a circle who waits for the fewest goes first.
std::vector<std::vector<std::size_t>> waves_of(const guarantees::Assembly& a, std::set<std::size_t> chosen);

}  // namespace kk::agents
