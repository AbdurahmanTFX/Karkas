#include "gen_files.hpp"

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

#include "kk/code/gen.hpp"
#include "kk/core/error.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"

namespace kk::code {

namespace fs = std::filesystem;

bool has_files(const fs::path& dir, std::string_view ext_set) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return false;
  for (auto it = fs::recursive_directory_iterator(dir, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    // An exact extension of the set: a file without one (".gitkeep") is no source (".;" never matches).
    auto ext = it->path().extension().string();
    if (it->is_regular_file(ec) && !ext.empty() && core::contains(ext_set, ext + ";")) return true;
  }
  return false;
}

bool has_cpp(const fs::path& dir) { return has_files(dir, ".cpp;.cc;.cxx;"); }

kk::Result<bool> write_if_changed(const fs::path& p, const std::string& content) {
  if (fs::exists(p)) {
    auto old = core::read_file(p);
    if (old && *old == content) return false;
  }
  if (auto r = core::write_file(p, content); !r) return std::unexpected(r.error());
  return true;
}

void record(GenResult& g, const core::Schema& s, const fs::path& p, bool changed) {
  (changed ? g.written : g.unchanged).push_back(core::rel_str(s.root, p));
}

}  // namespace kk::code
