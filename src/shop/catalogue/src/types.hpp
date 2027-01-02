#pragma once
// The common types of the library (docs/adr/0114): their file, and the lines in, out and turn of a node.
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/ksl.hpp"
#include "kk/shop/catalogue.hpp"

namespace kk::shop {

inline constexpr std::string_view kTypesFile = "types.ksl";

void put_types(Catalogue& c, std::string_view text, const std::string& file);
VoidResult read_spoken(const project::Line& line, const std::string& file, Node& n);
void check_spoken(const Catalogue& c, const Node& n, std::vector<std::string>& out);
// What a function gives back is a plain value, a common type or said in a note of the card (docs/adr/0125).
void check_answers(const Catalogue& c, const Node& n, std::vector<std::string>& out);

}  // namespace kk::shop
