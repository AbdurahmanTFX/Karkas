#pragma once
// The files a target project gets: templates/target, embedded.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::base {

// Text of a template from templates/target, with {{vars}} applied.
Result<std::string> target_template(std::string_view name,
                                        const std::vector<std::pair<std::string, std::string>>& vars = {});

}  // namespace kk::base
