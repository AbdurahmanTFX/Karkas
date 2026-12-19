#include "kk/base/templates.hpp"

#include <optional>
#include <string_view>
#include <vector>

#include "embedded.hpp"

namespace kk::base::templates {

std::optional<std::string_view> get(std::string_view path) {
  for (const auto& e : embedded()) {
    if (e.path == path) return e.data;
  }
  return std::nullopt;
}

std::vector<std::string_view> list(std::string_view prefix) {
  std::vector<std::string_view> r;
  for (const auto& e : embedded()) {
    if (e.path.starts_with(prefix)) r.push_back(e.path);
  }
  return r;
}

}  // namespace kk::base::templates
