#pragma once
// What a plan and the laying of its code have in common.
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/shop/catalogue.hpp"

namespace kk::shop {

// The variant of this node a project takes: in the wanted language, else in the first of the project it has code in; standing on the first
// of the wanted bases it has such code for, else its own. "": no code in any of these languages.
std::string variant_for(const project::Project& p, const Node& n, std::string_view language, const std::vector<std::string>& bases);
// The base the origin of a card names, or none.
inline std::vector<std::string> bases_named(const project::ShopOrigin& from) { return from.base.empty() ? std::vector<std::string>{} : std::vector{from.base}; }

// The functions of the node as this variant has them: the types of the C++ header, the parameters of the others ("ttl?" may be left
// out).
std::vector<project::Port> functions_of(const Node& n, const std::string& variant);
// How one is made, "Cache(limit, ttl?, clock?)"; "" for a node of plain functions and in C++, where the header says it.
std::string made_with(const Node& n, const std::string& variant);

// A module as a classic script (docs/adr/0086): its exports are the fields of one global. The tests load it with require().
std::string as_classic_script(std::string_view module, std::string_view global);
std::string as_required_test(std::string_view module);
// The first module of node a variant in JavaScript imports, "node:fs"; none: a browser runs it.
std::optional<std::string> needs_node(const Node& n, std::string_view variant = "javascript");

}  // namespace kk::shop
