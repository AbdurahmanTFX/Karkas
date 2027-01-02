#pragma once
// The CMakeLists.txt of a target project (5.5) as text: made from the schema, and read again (its hash, its targets).
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/project/schema.hpp"

namespace kk::analysis {

// The CMakeLists.txt text for the schema (with its karkas-hash line).
std::string gen_cmake(const project::Schema& schema);

// Hash embedded in a generated CMakeLists.txt, and the hash of its body.
struct CmakeHashes {
  bool generated = false;
  std::string declared;
  std::string actual;
};
CmakeHashes cmake_hashes(std::string_view text);

// True when the project has a CMakeLists.txt that Karkas did not generate (imported code): Karkas
// then builds it as it is and never writes it (ADR 0016).
bool has_own_cmake(const std::filesystem::path& root);

// Karkas writes the build of this project: C++ in blocks of its own (or nothing yet), and no CMakeLists.txt that came with it.
// Imported code is built by its project (ADR 0009): with its CMakeLists.txt, or with [project] build_command (a Makefile).
bool generates_cmake(const project::Schema& schema);
// `build` of project.ksl names no other way (docs/adr/0129): "make", "meson", "own".
bool built_by_cmake(const project::Project& p);

// The target of a block: its id with underscores, "blk_" before a name CMake keeps for itself.
std::string cmake_target(std::string_view block_id);

// The targets of the CMakeLists.txt Karkas generated (`cmake_text`) that build and test `blocks`: each block's
// library or program, its _tests and _integration programs (CMake builds what they link). None, meaning the whole
// project, when a block is a group (its tests are its children's), is unknown or has no target (ADR 0083).
std::vector<std::string> cmake_targets_of(const project::Schema& schema, std::string_view cmake_text, const std::vector<std::string>& blocks);

// The block that an output of such a build belongs to ("CMakeFiles/dsp_gain.dir/...", "libdsp_gain.a", "dsp_gain_tests", the
// program named after the project): what ninja says it could not write (docs/adr/0085). "" for none.
std::string block_of_output(const project::Schema& schema, std::string_view output);

}  // namespace kk::analysis
