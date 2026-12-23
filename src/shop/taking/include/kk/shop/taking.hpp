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
  bool anyway = false;             // into a project with imported code too: only a person says so
};

struct TakePlan {
  std::string diff;                 // for a proposal, C-NNNN
  std::vector<std::string> blocks;  // it brings, what a node works with before the node
  std::vector<std::string> notes;
};
// The cards of these nodes and of what they work with. A node the project has already is not taken again.
Result<TakePlan> plan_take(const project::Schema& s, const Catalogue& c, const std::vector<std::string>& nodes, const TakeOptions& o = {});

// A new card that names a node (origin shop:cache) and leaves the rest open gets it from the shop. What the node does is fixed: a
// function, a guarantee or a link of the card that the node does not have is an error that says so.
Result<project::Block> fill_card(const project::Schema& s, const Catalogue& c, project::Block card);
// The same for the new blocks of a diff. A diff without such blocks comes back as it is.
Result<std::string> fill_change(const project::Schema& s, const Catalogue& c, std::string_view diff);

struct Laid {
  std::vector<std::string> blocks;  // that got their code
  std::vector<std::string> files;   // from the root of the project
  std::vector<std::string> notes;
};
// The code, the tests, the words and the formula of every block that comes from the shop and has no code of its own yet.
Result<Laid> lay_code(const std::filesystem::path& root, const Catalogue& c);
std::string to_text(const Laid& l);  // "" = nothing was laid and there is nothing to say

}  // namespace kk::shop
