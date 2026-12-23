#pragma once
// Markdown as text the mouse selects (docs/adr/0098): an answer of the AI in the chat. Every block is a piece of a TextSelect, so a
// selection goes on from one to the next and takes words, not markup. Only tables are drawn by markdown_view.
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/markdown.hpp"
#include "kk/gui/selectable.hpp"

namespace kk::gui::ui {

// A block of the text, made ready to be drawn: once for a text and again when the palette changes, whose colors it has.
struct MdPiece {
  base::md::Block block;
  std::string text;  // what is read of it: words, code
  std::vector<TextSpan> spans;
  struct Link {
    std::size_t begin = 0, end = 0;  // bytes of `text`
    std::string href;
  };
  std::vector<Link> links;
};
std::vector<MdPiece> md_pieces(std::string_view markdown);

// Draws them at the cursor, `width` wide; the destination of a link that was clicked, "" when none was.
std::string markdown_text(TextSelect& sel, const char* id, const std::vector<MdPiece>& pieces, float width);

}  // namespace kk::gui::ui
