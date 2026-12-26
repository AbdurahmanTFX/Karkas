#pragma once
// What a client reads of a schema change (bugs.txt 41): it wrote the diff itself a moment ago, and every line of an answer is sent again
// with each later step of its chat.
#include <string>
#include <string_view>

namespace kk::mcp {

// The answer to a proposal without the text of the cards: each card with its size, and the lines that are not in `diff`, the client's own.
std::string short_proposal(std::string_view answer, std::string_view diff);
// A stored change: of a card it changes the lines around the change, of a new one its size, the change itself holds its lines.
std::string short_change(std::string_view answer);

}  // namespace kk::mcp
