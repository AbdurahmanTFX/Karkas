#include "several.hpp"

#include <fmt/format.h>

#include "kk/base/text.hpp"

namespace kk::build {

std::string several(const std::vector<std::string>& names, std::size_t most) {
  if (names.size() <= most) return base::join(names, ", ");
  return base::join(std::vector(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(most)), ", ") + fmt::format(" and {} more", names.size() - most);
}

}  // namespace kk::build
