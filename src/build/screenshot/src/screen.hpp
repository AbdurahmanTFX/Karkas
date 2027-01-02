#pragma once
#include <map>
#include <string>

namespace kk::build {

// What a program on the screen needs of this environment, which the runner leaves out with the secrets.
std::map<std::string, std::string> display_environment();

}  // namespace kk::build
