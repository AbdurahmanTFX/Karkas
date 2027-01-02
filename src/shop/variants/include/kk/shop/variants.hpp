#pragma once
// A variant of a block of the library by somebody else than its author (docs/adr/0135): the same functions and guarantees in another language or
// on another base. It comes out as the next version of the block, with the name of who wrote it; nothing else of the block is touched.
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/shop/catalogue.hpp"

namespace kk::shop {

struct Begun {
  std::filesystem::path folder;     // of the block: ".../my_blocks/cache"
  int version = 0;                  // it will have
  bool there = false;               // it was begun before, and nothing was written over
  std::vector<std::string> files;   // of the variant, from that folder: "python.redis/cache.py"
  std::vector<std::string> write;   // what is left to whoever writes it, a line each
};
// Lays the block with its next version into `folder`/<name>, beside it what the variant begins with: on a base the language's own code, when the
// block has it. A block that lies there already in that version gets the variant beside what it has.
Result<Begun> begin_variant(const Node& n, const std::string& variant, const std::string& writer, const std::filesystem::path& folder);

// What `writer` does to a block somebody else published.
struct Added {
  std::vector<std::string> variants;  // new, or their own and changed
  std::vector<std::string> touched;   // everything that is more than that: "python/cache.py", "node.ksl: group web". Nobody but the author may
};
Added added(const Node& before, const Node& now, const std::string& writer);

}  // namespace kk::shop
