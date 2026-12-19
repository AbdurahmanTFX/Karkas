#include "kk/base/generated.hpp"

#include <expected>
#include <filesystem>
#include <string>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"

namespace kk::base {

VoidResult write_generated(const std::filesystem::path& root, const std::filesystem::path& path, const std::string& content, GenResult& out) {
  const auto rel = rel_str(root, path);
  if (std::filesystem::exists(path)) {
    if (auto old = read_file(path); old && *old == content) {
      out.unchanged.push_back(rel);
      return {};
    }
  }
  if (auto r = write_file(path, content); !r) return std::unexpected(r.error());
  out.written.push_back(rel);
  return {};
}

}  // namespace kk::base
