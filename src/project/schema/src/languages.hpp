#pragma once
// The language of each block in a project of several (docs/adr/0120): a page in JavaScript whose pictures Python makes. Read from the cards,
// and from the files where they are written.
#include <map>
#include <string>

#include "kk/project/schema.hpp"

namespace kk::project {

// Block -> the id of its language: its line `lang` or that of the group around it, the library's, its files, that of the blocks it is
// linked to by calls (they run in one program), for the entry block the first of the project. A block with code that is not in here could
// be in any of them.
std::map<std::string, std::string> languages_of(const Schema& s);

// html, JavaScript first and another language beside it: the page opens from its file like one of JavaScript alone, unless its scripts are
// modules already or its entry block is a program of node.
bool is_mixed_page(const Schema& s);

}  // namespace kk::project
