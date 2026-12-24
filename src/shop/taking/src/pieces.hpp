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

// The language of the project the code of this node is taken in: the wanted one, else the first it has code in. "": none of them.
std::string language_for(const project::Project& p, const Node& n, std::string_view wanted);

// The functions of the node as its code in this language has them: the types of the C++ header, the parameters of the others ("ttl?" may
// be left out).
std::vector<project::Port> functions_of(const Node& n, const std::string& language);
// How one is made, "Cache(limit, ttl?, clock?)"; "" for a node of plain functions and in C++, where the header says it.
std::string made_with(const Node& n, const std::string& language);

// A module as a classic script (docs/adr/0086): its exports are the fields of one global. The tests load it with require().
std::string as_classic_script(std::string_view module, std::string_view global);
std::string as_required_test(std::string_view module);
// The first module of node the code of a language imports, "node:fs"; none: a browser runs it.
std::optional<std::string> needs_node(const Node& n);

}  // namespace kk::shop
