#pragma once
// Nodes of the shop in a project (docs/adr/0096): the change of the schema that brings their cards, and their code once somebody has
// approved it. From then on the block belongs to the project; nothing keeps it in step with the shop.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/shop/catalogue.hpp"

namespace kk::shop {

struct TakeOptions {
  std::string into;                // a group of the project; "" = the top
  std::string language;            // "" = the first one of the project the node has code in
  std::vector<std::string> users;  // blocks that call the nodes
  bool anyway = false;             // into a project with imported code too, over code that was changed: only a person says so
  std::vector<std::string> bases = {};  // what the code stands on, "sqlite": a node takes the first it has such a variant for, else its own code
  bool renew = false;              // the newest version of blocks that are there, without names of all; only of code nobody has changed (docs/adr/0112)
};

// The functions of the node as this variant has them: the types of the C++ header, the parameters of the others ("ttl?" may be left
// out).
std::vector<project::Port> functions_of(const Node& n, const std::string& variant);
// How one is made, "Cache(limit, ttl?, clock?)"; "" for a node of plain functions and in C++, where the header says it.
std::string made_with(const Node& n, const std::string& variant);

struct TakePlan {
  std::string diff;                 // for a proposal, C-NNNN
  std::vector<std::string> blocks;  // it brings, what a node works with before the node
  std::vector<std::string> notes;
};
// The cards of these nodes and of what they work with. A node the project has already is not taken again.
Result<TakePlan> plan_take(const project::Schema& s, const Catalogue& c, const std::vector<std::string>& nodes, const TakeOptions& o = {});

struct Taken {
  project::Change change;
  std::vector<std::string> blocks, notes;  // of the plan; the reason of the change tells the notes too
};
// The plan as a change of this project, in the name of `from`; it waits for its approval. The change names the folders of nodes that are not the
// project's own, so that its approval finds their code (docs/adr/0123).
Result<Taken> take(const std::filesystem::path& root, const Catalogue& c, const std::vector<std::string>& nodes, const TakeOptions& o, const std::string& from);
// Blocks that came with others of the library and that nothing needs any more; one somebody asked for is never among them (docs/adr/0112).
std::vector<std::string> idle(const project::Schema& s, const Catalogue& c);
// The change that takes them out of the schema; their code goes with it when it is laid.
Result<Taken> tidy(const std::filesystem::path& root, const Catalogue& c, const std::string& from);
// The nodes with code in a language of the project that are not there yet: what its architect may choose from. None in a project with
// imported code.
std::vector<const Node*> offers(const project::Schema& s, const Catalogue& c);

// A new card that names a node (origin shop:cache) and leaves the rest open gets it from the shop. What the node does is fixed: a
// function, a guarantee or a link of the card that the node does not have is an error that says so.
Result<project::Block> fill_card(const project::Schema& s, const Catalogue& c, project::Block card);
// The same for the cards of a project, as a person writes them; the blocks it was done for.
Result<std::vector<std::string>> fill_cards(const std::filesystem::path& root, const Catalogue& c);
// The same for the new blocks of a diff. A diff without such blocks comes back as it is.
Result<std::string> fill_change(const project::Schema& s, const Catalogue& c, std::string_view diff);
// A change somebody proposes who may name nodes: the cards are filled in, then edit.cards checks and stores it. `lang` ("python", "javascript
// html css") is what a project in `lang auto` without code gets with its approval; one that has a language keeps it (docs/adr/0123).
VoidResult check_proposal(const std::filesystem::path& root, std::string_view diff);
Result<project::Change> propose_change(const std::filesystem::path& root, const std::string& from, const std::string& reason, std::string_view diff, std::string_view lang = {});

struct Laid {
  std::vector<std::string> blocks;  // that got their code
  std::vector<std::string> files;   // from the root of the project
  std::vector<std::string> notes;
  std::vector<std::string> renewed = {};  // of the blocks: another version or variant of the library stood there
};
// The code, the tests, the words and the formula of every block that comes from the shop and has no code of its own yet.
Result<Laid> lay_code(const std::filesystem::path& root, const Catalogue& c);
// The blocks whose code lay_code would put another version or variant of the library in the place of. It writes nothing.
std::vector<std::string> to_renew(const std::filesystem::path& root, const Catalogue& c);
// A project of its own in `folder` with this node and what it works with, nothing else: to measure it, or to look at it. What is wrong with
// the node comes back in words; an error: there is no project.
Result<std::vector<std::string>> lay_alone(const Catalogue& c, const Node& n, const TakeOptions& how, const std::filesystem::path& folder);
std::string to_text(const Laid& l);  // "" = nothing was laid and there is nothing to say

}  // namespace kk::shop
