#pragma once
// What the files and folders of a project are by their names, where a project begins, and where this Karkas is.
#include <filesystem>
#include <string_view>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"

namespace kk::project {

namespace fs = std::filesystem;

// A file of a language Karkas knows (languages(): C/C++, Python, Go, Rust, shell, ...; ADR 0051).
bool is_code_file(const fs::path& p);
// A build tree by its folder name: build, build-debug, build_linux, build.x, build64, buildRelease — not
// builder or buildings ("build" then a lowercase letter is a word of its own: leveldb's db/builder).
bool is_build_dir_name(std::string_view name);
// A folder to pass over as a build tree: such a name and no block.ksl in it (a block may be called
// build_steps). Does not check that `dir` is a folder.
bool is_build_dir(const fs::path& dir);
// A folder that holds no module of the program: other projects' code and tests (third_party, vendor, external, tests,
// ...). Import leaves it out (docs/adr/0009, 0048) and the drift check of an imported project finds no orphans in it.
bool is_foreign_dir(std::string_view name);
// A folder in which nobody writes the program (docs/adr/0124): a build tree, what tools keep (".git", node_modules, _deps, __pycache__,
// a virtual environment of Python), its tests, a project of its own (project.ksl).
bool is_no_code_dir(const fs::path& dir);
// A test program by its name: foo_test.cc, foo_unittest.cc, foo-test.cpp, foo.test.cpp, test_foo.cpp,
// tst_foo.cpp, FooTest.cpp, test.cpp. Never a header.
bool is_test_source(const std::filesystem::path& p);
// `dir` holds, at any depth, a file with one of the extensions (".cpp;.cc;"); C++ sources of every extension.
bool has_files(const fs::path& dir, std::string_view ext_set);
bool has_cpp(const fs::path& dir);

// Finds the project root: the nearest ancestor of `start` holding project.ksl.
Result<fs::path> find_project_root(const fs::path& start);

// The karkas command line program, for what has to start it (an MCP client's config, the sessions of the agents'
// turns, karkas-gui's chat): `self` when it is karkas, else the one next to it (a package has karkas-gui and karkas in
// one folder) or in the cli folder beside (a build tree), else the one on PATH; "" when there is none. Never the bare
// name: a client told to run "karkas" where PATH does not have it starts nothing and says nothing (docs/adr/0084).
fs::path karkas_cli(const fs::path& self = base::self_executable());

}  // namespace kk::project
