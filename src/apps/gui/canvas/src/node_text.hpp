#pragma once
// Ids and fitted texts of the nodes on the schema.
#include <cstdint>
#include <string>
#include <string_view>

namespace kk::gui {

// The id of a node, a pin or a link of the node editor, from its name.
std::uintptr_t hid(std::string_view s);

// The longest prefix of `s` (whole UTF-8 characters) that fits `width` with "…"; the same label at the same width (and font
// size) is fitted once, not every frame.
std::string fit(const std::string& s, float width);

}  // namespace kk::gui
