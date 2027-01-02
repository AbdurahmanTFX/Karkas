#pragma once
// The text of project.ksl with another language or build (builds.cpp); everything else in it stays as its person wrote it.
#include <string>

namespace kk::edit {

// With `value` behind `key`: in the place of the line that is there, else behind `lang`; "" takes the line out. The comment on the line stays, and
// the ends of the lines are as they were.
std::string with_line(const std::string& text, const std::string& key, const std::string& value);
// Without the line of C++ behind `key`: one the person wrote stays as a comment, one that Karkas writes by itself goes.
std::string without_cpp(const std::string& text, const std::string& key, const std::string& usual);
// The other way: the line the person had, else the usual one. `set`: there is one.
std::string with_cpp(const std::string& text, const std::string& key, const std::string& usual, bool set);

}  // namespace kk::edit
