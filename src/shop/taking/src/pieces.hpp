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
// The code of this variant as it stands in the folder of a block: from the root of the project -> text.
std::map<std::string, std::string> files_in(const project::Schema& s, const std::string& block, const Node& n, const std::string& variant);
// The variant whose files all stand there as the library gave them. "": there are none, or somebody has changed them: they are the
// project's own now, nothing replaces them.
std::string untouched_variant(const project::Schema& s, const std::string& block, const Node& n);
bool same_as_given(const project::Schema& s, const std::string& path, const std::string& text);  // git may have changed the ends of lines
// Why the code of `variant` cannot come in the place of that of `has`: a file somebody else wrote stands where one of it belongs. "": it can.
std::string in_the_way(const project::Schema& s, const std::string& block, const Node& n, const std::string& has, const std::string& variant);
// The base the origin of a card names, or none.
inline std::vector<std::string> bases_named(const project::ShopOrigin& from) { return from.base.empty() ? std::vector<std::string>{} : std::vector{from.base}; }

// A module as a classic script (docs/adr/0086): its exports are the fields of one global. The tests load it with require().
std::string as_classic_script(std::string_view module, std::string_view global);
std::string as_required_test(std::string_view module);
// The first module of node a variant in JavaScript imports, "node:fs"; none: a browser runs it.
std::optional<std::string> needs_node(const Node& n, std::string_view variant = "javascript");

}  // namespace kk::shop
