#pragma once
// One of several, as a button with the name of what is chosen and a list under it: the filters of the library, the languages and the build of a
// project.
#include <string>
#include <utility>
#include <vector>

namespace kk::gui::ui {

using Options = std::vector<std::pair<std::string, std::string>>;  // what is kept, how it is called

// Those whose name or value holds what was typed.
Options matching(const Options& options, const std::string& typed);
// `any`: the first line, for none of them, with a field to search in over it; nullptr: one is always chosen. True when one
// was picked, the one that was chosen already too.
bool choice(const char* id, const std::string& name, const char* any, std::string* value, const Options& options);
// Several of them, in the order they were chosen in; the list stays open. True when they changed.
bool choices(const char* id, const std::string& name, std::vector<std::string>* values, const Options& options);

}  // namespace kk::gui::ui
