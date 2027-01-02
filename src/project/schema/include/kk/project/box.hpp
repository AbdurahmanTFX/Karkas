#pragma once
// What the boxes of a schema leave out of the folders they stand for (docs/adr/0124): code that is in no block, and why.
#include <string>
#include <string_view>
#include <vector>

#include "kk/project/schema.hpp"

namespace kk::project {

struct LeftOut {
  std::string path;  // "src/build/", a folder with code in it; "src/a_test.c"
  std::string why;
};
// By path. What tools keep for themselves (node_modules, .git, a virtual environment) is not told.
std::vector<LeftOut> left_out_of_boxes(const Schema& s);
// Why this file or folder is in no box, "" when nothing leaves it out.
std::string why_outside(const Schema& s, std::string_view path);

}  // namespace kk::project
