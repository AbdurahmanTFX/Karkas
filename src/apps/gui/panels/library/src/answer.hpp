#pragma once
// The question to a model, `karkas shop ask`, and the line it ends with (docs/adr/0103).
#include <string>
#include <vector>

#include "kk/agents/advice.hpp"
#include "kk/shop/wanted.hpp"

namespace kk::gui {

struct Answer {
  agents::Advised given;
  std::string error;  // why there is no answer
  [[nodiscard]] const agents::Advice* about(const std::string& node) const;
};

std::vector<std::string> ask_args(const shop::Wanted& w, bool russian);  // for `karkas`
Answer answer_from(const std::string& line);

}  // namespace kk::gui
