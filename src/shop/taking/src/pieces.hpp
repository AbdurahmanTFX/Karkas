#pragma once
// What a plan and the laying of its code have in common.
#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/shop/catalogue.hpp"

namespace kk::shop {

// The variant of this node a project takes: in the wanted language, else in the first of the project it has code in; standing on the first
// of the wanted bases it has such code for, else its own. "": no code in any of these languages.
std::string variant_for(const project::Project& p, const Node& n, std::string_view language, const std::vector<std::string>& bases);
// The code of this variant as it stands in the folder of a block: from the root of the project -> text. `flat`: the scripts of a page as Karkas
// laid them up to 0.5.0, without the indentation of their lines and with one put into their texts (T-0029).
std::map<std::string, std::string> files_in(const project::Schema& s, const std::string& block, const Node& n, const std::string& variant, bool flat = false);
// The variant whose files all stand there as the library gave them. "": there are none, or somebody has changed them: they are the
// project's own now, nothing replaces them.
std::string untouched_variant(const project::Schema& s, const std::string& block, const Node& n);
bool same_as_given(const project::Schema& s, const std::string& path, const std::string& text);  // git may have changed the ends of lines
// Why the code of `variant` cannot come in the place of the files the library laid there: one somebody else wrote stands where one of it
// belongs. "": it can.
std::string in_the_way(const project::Schema& s, const std::string& block, const Node& n, const std::set<std::string>& had, const std::string& variant);

project::Scalar written(std::string value);
// The card of a node in this variant, without its formula: that comes with the code it was written for. A card without code names the
// language that was asked for, lest code in another one is laid for it.
project::Block card_of(const project::Schema& s, const Node& n, const std::string& id, const std::string& variant, const std::string& asked = {});
// The line origin says which blocks it is handed: `id_of` gives the one of this project for a node it works with, "" = there is none.
void say_taken(project::Block& card, const Node& n, const std::function<std::string(const std::string&)>& id_of);
std::string plain_card(const project::Block& b);  // its lines without the formula

// The note of a block nobody asked for: another one of the library works with it (docs/adr/0112).
inline constexpr std::string_view kCameWith = "came with ";
inline bool came_along(const project::Block& b) {
  return std::ranges::any_of(b.notes, [](const project::TextItem& n) { return n.text.starts_with(kCameWith); });
}

// What the library laid into a project, by block: .karkas/library.json (docs/adr/0112). It tells later whether somebody has changed the code,
// also when the library has another version by then.
struct Received {
  std::string node, variant;
  int version = 0;
  int forced = 0;      // a person said that this version comes in its place, whatever was changed
  bool along = false;  // nobody asked for it
  std::string card;    // as the library gave it
  std::map<std::string, std::string> files;  // from the root of the project -> the sum of the text
  bool operator==(const Received&) const = default;
  [[nodiscard]] std::set<std::string> paths() const;
};
using Record = std::map<std::string, Received>;
Record read_record(const std::filesystem::path& root);
VoidResult write_record(const std::filesystem::path& root, const Record& r);
Received received(const project::Schema& s, const project::Block& b, const Node& n, const std::string& variant);
Received as_it_stands(const std::filesystem::path& root, Received r);  // with the sums of the files that lie there: an older Karkas laid them otherwise
// "blocks/cache/cache.py was changed since it was taken"; "": all of it stands there as it was given.
std::string changed_since(const std::filesystem::path& root, const Received& r);
// The base the origin of a card names, or none.
inline std::vector<std::string> bases_named(const project::ShopOrigin& from) { return from.base.empty() ? std::vector<std::string>{} : std::vector{from.base}; }

// A module as a classic script (docs/adr/0086): its exports are the fields of one global. The tests load it with require(),
// and what helps them too.
std::string as_classic_script(std::string_view module, std::string_view global, bool flat = false);
std::string as_required_test(std::string_view module, bool flat = false);
// What a variant in JavaScript needs that a page has not: a module of node, "node:fs", or a package, "react"; none: a browser runs it as it is.
std::optional<std::string> needs_node(const Node& n, std::string_view variant = "javascript");

}  // namespace kk::shop
