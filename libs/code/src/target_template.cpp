#include "kk/code/target_template.hpp"

#include <fmt/format.h>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/core/error.hpp"
#include "kk/core/text.hpp"
#include "kk/templates.hpp"

namespace kk::code {

kk::Result<std::string> target_template(std::string_view name, const std::vector<std::pair<std::string, std::string>>& vars) {
  auto t = templates::get("target/" + std::string(name));
  if (!t) return kk::fail("templates", fmt::format("missing template target/{}", name));
  return core::render_template(*t, vars);
}

}  // namespace kk::code
