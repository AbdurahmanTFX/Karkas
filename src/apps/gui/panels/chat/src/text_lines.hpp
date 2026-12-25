#pragma once
#include <string>
#include <utility>

namespace kk::gui {

// The first `n` lines of a text (and whether there is more).
std::pair<std::string, bool> head_lines(const std::string& s, int n);

}  // namespace kk::gui
