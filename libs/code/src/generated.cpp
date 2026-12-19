#include "kk/code/generated.hpp"

#include <expected>
#include <filesystem>
#include <string>

#include "kk/core/error.hpp"
#include "kk/core/paths.hpp"

namespace kk::code {

kk::VoidResult write_generated(const std::filesystem::path& root, const std::filesystem::path& path, const std::string& content, GenResult& out) {
  const auto rel = core::rel_str(root, path);
  if (std::filesystem::exists(path)) {
    if (auto old = core::read_file(path); old && *old == content) {
      out.unchanged.push_back(rel);
      return {};
    }
  }
  if (auto r = core::write_file(path, content); !r) return std::unexpected(r.error());
  out.written.push_back(rel);
  return {};
}

}  // namespace kk::code
