#pragma once
// The table cmake/EmbedFiles.cmake writes into the build tree: every embedded text under its path.
#include <span>
#include <string_view>

namespace kk::base::templates {

struct Embedded {
  std::string_view path;
  std::string_view data;
};
std::span<const Embedded> embedded();

}  // namespace kk::base::templates
