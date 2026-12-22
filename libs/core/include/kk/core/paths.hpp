#pragma once
// Path and file utilities.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/core/error.hpp"

namespace kk::core {

namespace fs = std::filesystem;

fs::path normalize(const fs::path& p);  // weakly_canonical, lexically normal
// True if `p` is `root` or inside it (both normalized; symlinks resolved).
bool is_within(const fs::path& root, const fs::path& p);
std::string rel_str(const fs::path& root, const fs::path& p);  // generic, '/' separators

// A picture named in a text for an MCP client (docs/adr/0093): a line "[image] <absolute path>".
inline constexpr std::string_view kImageLine = "[image] ";
// The pictures such lines of `text` name that may go out: existing .png, .jpg and .jpeg files under
// <project>/.karkas/design/, in order, each once.
std::vector<fs::path> design_images(std::string_view text, const fs::path& project);

Result<std::string> read_file(const fs::path& p);
// Atomic write: temp file in the same directory + rename. Creates parent dirs.
VoidResult write_file(const fs::path& p, std::string_view content);
VoidResult append_file(const fs::path& p, std::string_view content);

// "stream.ring" → "stream_ring" (CMake target names, 5.5).
std::string target_name(std::string_view block_id);

// A file of a language Karkas knows (core::languages(): C/C++, Python, Go, Rust, shell, ...; ADR 0051).
bool is_code_file(const fs::path& p);

// A build tree by its folder name: build, build-debug, build_linux, build.x, build64, buildRelease — not
// builder or buildings ("build" then a lowercase letter is a word of its own: leveldb's db/builder).
bool is_build_dir_name(std::string_view name);
// A folder to pass over as a build tree: such a name and no block.ksl in it (a block may be called
// build_steps). Does not check that `dir` is a folder.
bool is_build_dir(const fs::path& dir);

// The running executable. After a rebuild replaced it, /proc/self/exe reads "<path> (deleted)":
// the new file at <path> is taken then (bugs.txt 9). "" when it cannot be found.
fs::path self_executable();

// The karkas command line program, for what has to start it (an MCP client's config, the sessions of the agents'
// turns, karkas-gui's chat): `self` when it is karkas, else the one next to it (a package has karkas-gui and karkas in
// one folder) or in the cli folder beside (a build tree), else the one on PATH; "" when there is none. Never the bare
// name: a client told to run "karkas" where PATH does not have it starts nothing and says nothing (docs/adr/0084).
fs::path karkas_cli(const fs::path& self = self_executable());

// Finds the project root: the nearest ancestor of `start` holding project.ksl.
Result<fs::path> find_project_root(const fs::path& start);

}  // namespace kk::core
