#pragma once
// What the online library asks of a node before it takes it (docs/adr/0104). Only what a program can tell: whether a block is useful, general
// and harmless is said by a person.
#include <string>
#include <string_view>
#include <vector>

#include "kk/shop/catalogue.hpp"

namespace kk::shop {

// A place where the code does more than compute.
struct Use {
  std::string right;  // "net", "files", "process", "env"; "code": it runs code from a text or a library it loads itself
  std::string file;   // "python/cache.py"
  int line = 0;
  std::string word;   // what says so: "socket"
};
// Of the code of one variant, not of its tests and its example. Found by words: a hint for people, no proof that there is nothing else.
std::vector<Use> rights_used(const Node& n, std::string_view variant);

// One line each; empty: a person may look at it.
std::vector<std::string> lacking(const Catalogue& c, const Node& n);

}  // namespace kk::shop
