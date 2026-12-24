#include "log_lines.hpp"

#include <filesystem>
#include <string>
#include <utility>

#include "kk/base/text.hpp"

namespace kk::build {

std::string without_root(std::string line, const std::filesystem::path& root) {
  if (root.empty()) return line;
  line = base::replace_all(std::move(line), root.generic_string() + "/", "");
#ifdef _WIN32
  line = base::replace_all(std::move(line), std::filesystem::path(root).make_preferred().string() + "\\", "");
#endif
  return line;
}

}  // namespace kk::build
