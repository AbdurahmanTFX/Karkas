#pragma once
// Data a block gets from a third one (docs/adr/0091): the page calls content.texts() and passes the result to
// gallery.render(root, texts). The two blocks have no link, so neither agent sees the other, and in a language without declared
// types nothing says which keys the data has. Found from the cards alone: a parameter is named like the function that makes it.
#include <string>
#include <string_view>
#include <vector>

#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::project {

struct Handed {
  std::string fn, param;          // of the block that gets it
  std::string source, source_fn;  // the block and its function that make it
  std::string ret;                // what the card says it returns
  bool operator==(const Handed&) const = default;
};
// What the functions of `b` are handed: render(root, texts) <- content:texts, wash(mask) <- pig:body_mask, draw(tool) <-
// tools:tools, draw(state) <- wash_state:create; the function of the whole name goes before one that only ends like it, and what a
// note says before both ("labels: what content:texts returns"). Only data (no text, number or bool) of a block that meets `b` in a block using both.
std::vector<Handed> handed_data(const Schema& schema, const Block& b);

// The notes and guarantees of `block` (the source, or the one that gets the data) that say what the data looks like:
// "texts: { title, hint }", "texts keys: title, hint".
std::vector<std::string> shape_notes(const Block& block, const Handed& h);

// The parameter's own name: "items" of "items", "items: Item[]", "Item[] items", "items = []".
std::string param_name(std::string_view param);

// A project outside C/C++ in which a language without declared types (JavaScript, Python, Ruby ...) is used: the shape of
// its data stands nowhere but in the cards.
bool shapes_on_cards(const Project& p);

}  // namespace kk::project
