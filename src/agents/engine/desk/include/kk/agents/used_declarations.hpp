#pragma once
// Which declarations of a neighbour an agent needs: the identifiers its block and its task use, and the lines of a big
// header that declare them (ADR 0026, 0029).
#include <cstddef>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

// Identifiers a block uses (its card, api/, tests and, for a worker, impl/): the declarations of
// a big neighbor header an agent sees are these, the rest is one read_file away (ADR 0026).
std::set<std::string> used_identifiers(const project::Schema& s, const std::string& block, Role role, const std::string& card);

// The functions of an imported block its task names — by the card's fn names or their C++ names
// (handle_event or HandleEvent, save) — and the identifiers of their bodies: what the worker of this
// task needs from the linked headers, not what the whole 6 000-line file uses (ADR 0029). Empty
// when the task names none of them or no body is found: the caller then takes the whole block.
std::set<std::string> focus_identifiers(const project::Schema& s, const std::string& block, const std::string& task,
                                        std::vector<std::string>* names);

// A neighbor's api/: a small header whole, a big one as the declarations the block uses.
void add_neighbor_api(std::string& out, const fs::path& dir, const std::string& label, const std::set<std::string>& used,
                      std::size_t& budget);

// A header of an imported neighbor: only the declarations the block uses (a big class as its head,
// labels and used public members). False, and nothing written, when it has none or they do not fit.
bool add_used_declarations(std::string& out, const fs::path& f, const std::string& name, const std::set<std::string>& used,
                           std::size_t& budget);

}  // namespace kk::agents
