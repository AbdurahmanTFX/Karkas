#pragma once
// What the shop has as text (docs/adr/0096), short enough for an agent: the commands, the MCP server, the prompt of the architect.
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/lattice.hpp"
#include "kk/shop/taking.hpp"
#include "kk/shop/wanted.hpp"

namespace kk::shop {

// One line a node, by group; the kits last. `only`: of those it lets through.
std::string list_text(const Catalogue& c, bool russian = false, const Filter& only = {});
std::string list_text(const std::vector<const Node*>& nodes, bool russian = false);  // in this order
// "Python", "Python on SQLite".
std::string variant_text(const Node& n, std::string_view variant);
// All of a node: what it is for, its functions and modes, what it guarantees and by how many cases, what it leaves to others, the variants of
// its code, what its tests notice.
std::string node_text(const Catalogue& c, const Node& n, bool russian = false);
// The nodes a description found, under each what it has of every line of it.
std::string to_text(const Catalogue& c, const std::vector<Hit>& hits, bool russian = false);
std::string to_text(const Choice& c);
std::string to_text(const Taken& t);  // the change that waits
std::string to_text(const Family& f);
std::string types_text(const Catalogue& c, bool russian = false);  // the common types, and who speaks them (docs/adr/0114)
std::string to_text(const Catalogue& c, const Way& w, bool russian = false);
// For whoever designs the project: how a card takes a node, and the nodes it may take. `open`: the language is not chosen yet.
std::string offer_text(const std::vector<const Node*>& nodes, bool open = false);  // "" without nodes

// What somebody asks of the shop, a person or an agent. Nothing asked: the list.
struct Ask {
  Wanted wanted;                   // the nodes that do what is described; only a filter: all it lets through
  std::string node;                // all of one node
  std::string about;               // how this one is used: its description, with how.language the example in it too
  std::vector<std::string> needs;  // the smallest choices that guarantee this: "keeps(session)", "passwords.G1"
  std::vector<std::string> take;   // a change that brings these; it waits for its approval
  TakeOptions how;                 // of `take`
  std::vector<std::string> join;   // two places or common types: how what the first gives becomes what the second takes; "types": all of them
  bool russian = false;
};
// `from` is who proposes the change of `take`.
Result<std::string> answer(const std::filesystem::path& root, const Catalogue& c, const Ask& ask, const std::string& from);

}  // namespace kk::shop
