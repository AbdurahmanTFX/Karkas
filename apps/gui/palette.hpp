#pragma once
// The search of everything (docs/adr/0071): one field that finds blocks, functions, notes, commands and projects. Here the
// choice of what fits the words typed, without a window; ui_header.cpp draws it.
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace kk::gui {

struct PaletteItem {
  enum class Kind { Command, Block, Function, Note, Project } kind = Kind::Command;
  std::string text;    // what is shown and searched first
  std::string detail;  // after it, quieter; searched too, for less
  int icon = 0;        // Icon
  std::string target;  // the block, the project's folder, the id of the command (keys.hpp)
};

// How well `text` fits the words: 0 = not at all. The start of a name is worth more than the start of a word in
// it, that more than the middle of a word, that more than its letters in order ("tgl" for "toggle").
int palette_score(std::string_view query, const std::string& text, const std::string& detail = "");

// The items that fit, the best first, at most `limit`. Nothing typed: the commands, as they are listed.
std::vector<std::size_t> palette_find(std::string_view query, const std::vector<PaletteItem>& items, std::size_t limit);

}  // namespace kk::gui
