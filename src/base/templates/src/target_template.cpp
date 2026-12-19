#include "kk/base/target_template.hpp"

#include <fmt/format.h>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"

namespace kk::base {

Result<std::string> target_template(std::string_view name, const std::vector<std::pair<std::string, std::string>>& vars) {
  auto t = templates::get("target/" + std::string(name));
  if (!t) return kk::fail("templates", fmt::format("missing template target/{}", name));
  return render_template(*t, vars);
}

}  // namespace kk::base
