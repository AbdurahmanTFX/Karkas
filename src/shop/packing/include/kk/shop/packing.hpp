#pragma once
// A block of a project as a node of the shop (docs/adr/0096): its card with what it guarantees, its code, its tests and the words of its
// formula go into a folder of nodes ([shop] folders). What others need before they can believe it is said, not made up.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/schema.hpp"
#include "kk/shop/catalogue.hpp"

namespace kk::shop {

struct Packed {
  std::string node;
  std::vector<std::string> files;    // written, from the folder: "counter/node.ksl"
  std::vector<std::string> missing;  // before it is whole: a guarantee without a case, a test named otherwise
};
// `c`: the shop it goes to, its words are not written again. `as`: another name than the last one of the block. A block with links is
// refused: what a node needs is handed to it by whoever uses it.
Result<Packed> pack(const std::filesystem::path& root, std::string_view block, const std::filesystem::path& folder, const Catalogue& c, std::string_view as = {});
// Why it is refused, "" when it can be packed; only the structure is asked, not the guarantees.
std::string refusal(const project::Schema& s, std::string_view block);
std::string to_text(const Packed& p);

}  // namespace kk::shop
