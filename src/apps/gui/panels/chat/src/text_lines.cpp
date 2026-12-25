#include "text_lines.hpp"

#include <cstddef>
#include <string>
#include <utility>

namespace kk::gui {

std::pair<std::string, bool> head_lines(const std::string& s, int n) {
  std::size_t pos = 0;
  for (int i = 0; i < n; ++i) {
    pos = s.find('\n', pos);
    if (pos == std::string::npos) return {s, false};
    ++pos;
  }
  return {s.substr(0, pos > 0 ? pos - 1 : 0), true};
}

}  // namespace kk::gui
