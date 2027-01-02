#pragma once
// What a Makefile or a justfile has, as far as its text says it (builds.cpp). Nothing is started for it.
#include <string>

namespace kk::edit {

// A rule or a recipe with this name: "test:", "test: all", "test *args:", not "test := x".
bool has_target(const std::string& text, const std::string& name);
// There is one, and neither it nor what it needs sends something out, installs something or starts the program: nobody was asked, and it runs at each check.
bool stays_here(const std::string& text, const std::string& name);
// How it builds the program: "make", "make build", "make all". Bare `make` makes the first rule, which may send the program out or take its files
// away: it counts only where it is called all or build, or is seen to compile, and stays_here. "" = nothing that is seen to build.
std::string make_builds(const std::string& text);
// It is about C++ at all: a Makefile of a C++ project may be for its texts only.
bool compiles_cpp(const std::string& text);

}  // namespace kk::edit
