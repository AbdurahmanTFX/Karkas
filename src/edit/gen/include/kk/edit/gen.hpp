#pragma once
// Deterministic generation (8.3): CMakeLists.txt of the target project, mocks of neighbors, the probe header (12.5)
// and leaf skeletons.
#include <filesystem>
#include <string>
#include <string_view>

#include "kk/base/error.hpp"
#include "kk/base/generated.hpp"
#include "kk/project/schema.hpp"

namespace kk::edit {

using base::GenResult;  // what a writer of files did (the cards name it so)

inline constexpr std::string_view kSkeletonMarker = "karkas:skeleton";

// Writes CMakeLists.txt (and cmake/user.cmake when missing).
Result<GenResult> write_cmake(const project::Schema& schema);

// Mocks of the neighbors of `block` ("" or "all" = every leaf) into <leaf>/mocks/.
Result<GenResult> write_mocks(const project::Schema& schema, std::string_view block);

// blocks/shared/probe/api/karkas_probe.hpp (and its card when the block is missing).
Result<GenResult> write_probe(const project::Schema& schema);

// Empty impl/ and tests/ of new leaves (and main/compose of the entry). Outside C/C++ (project::flat_blocks) one starter file
// per block right in its folder; of a web page (project::is_page_project) classic scripts, the stylesheet and the page of the
// entry block that loads them (docs/adr/0086).
Result<GenResult> write_skel(const project::Schema& schema, std::string_view block);

// The global a classic script of a block defines: its id ("ui.gallery" -> ui_gallery), with "_block" after a name the
// browser or the language keeps for itself (history, name, export).
std::string script_global(std::string_view block);

// .github/workflows/karkas.yml (docs/adr/0070): karkas check on pull requests (against the base, as a comment)
// and on pushes to main, with the karkas release of `version` (checked against its SHA256SUMS). An existing
// workflow is kept unless `force`. Returns what was done.
Result<std::string> write_ci(const std::filesystem::path& root, std::string_view version, bool force);

}  // namespace kk::edit
