#pragma once
// Deterministic generation (8.3): CMakeLists.txt of the target project, mocks of neighbors, the probe header (12.5)
// and leaf skeletons.
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/core/error.hpp"
#include "kk/core/schema.hpp"

namespace kk::code {

inline constexpr std::string_view kGeneratedMarker = "karkas:generated";
inline constexpr std::string_view kSkeletonMarker = "karkas:skeleton";

struct GenResult {
  std::vector<std::string> written;    // files created or changed (relative paths)
  std::vector<std::string> unchanged;  // files that already had this content
  std::vector<std::string> skipped;    // hand-written files left alone
  std::vector<std::string> removed;    // generated files that are no longer needed
};

// Writes CMakeLists.txt (and cmake/user.cmake when missing).
kk::Result<GenResult> write_cmake(const core::Schema& schema);

// Mocks of the neighbors of `block` ("" or "all" = every leaf) into <leaf>/mocks/.
kk::Result<GenResult> write_mocks(const core::Schema& schema, std::string_view block);

// blocks/shared/probe/api/karkas_probe.hpp (and its card when the block is missing).
kk::Result<GenResult> write_probe(const core::Schema& schema);

// Empty impl/ and tests/ of new leaves (and main/compose of the entry). Outside C/C++ (core::flat_blocks) one starter file
// per block right in its folder; of a web page (core::is_page_project) classic scripts, the stylesheet and the page of the
// entry block that loads them (docs/adr/0086).
kk::Result<GenResult> write_skel(const core::Schema& schema, std::string_view block);

// The global a classic script of a block defines: its id ("ui.gallery" -> ui_gallery), with "_block" after a name the
// browser or the language keeps for itself (history, name, export).
std::string script_global(std::string_view block);

// Text of a template from templates/target (embedded), with {{vars}} applied.
// .github/workflows/karkas.yml (docs/adr/0070): karkas check on pull requests (against the base, as a comment)
// and on pushes to main, with the karkas release of `version` (checked against its SHA256SUMS). An existing
// workflow is kept unless `force`. Returns what was done.
kk::Result<std::string> write_ci(const std::filesystem::path& root, std::string_view version, bool force);

kk::Result<std::string> target_template(std::string_view name,
                                        const std::vector<std::pair<std::string, std::string>>& vars = {});

}  // namespace kk::code
