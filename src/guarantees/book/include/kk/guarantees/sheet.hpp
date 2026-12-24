#pragma once
// The formulas of one block, a group or the project as the window shows them (docs/adr/0095): plain data that outlives the book.
#include <string>
#include <string_view>
#include <vector>

namespace kk::guarantees {

class Book;

struct Sheet {
  struct Place {
    std::string function, path;  // from the root of the project
    int line = 0;
  };
  struct Give {
    std::string ref;    // "lib.fse:table.G1"
    std::string claim;  // "builds(table) @multithread"
    std::string means;  // its predicate and words, a line each
    std::string trust;  // code | requirement | test | human
    std::string doubt;
    std::vector<Place> evidence;
    std::vector<std::string> tests;
    double kill = -1;     // the share of small wrong changes the tests notice, -1: not measured
    bool inner = false;   // for the block only
    bool behind = false;  // its code changed, nobody looked at it since
  };
  struct Need {
    std::string ref, claim, means;
    std::string by;     // "lib.fse:table.G1", or how else it is met: "outside", "nobody"
    bool open = false;  // nobody gives it
  };
  struct Part {
    std::string id, name;
    std::string state;  // stub | carded | verified | human; fog: the block is not divided yet
    std::vector<std::string> functions;
    int lines = 0;
    bool behind = false;  // code beside the evidence changed: what is new nobody said
    std::vector<Give> gives;
    std::vector<Need> needs;
  };
  std::string scope;        // "" = the project
  bool leaf = false;        // a block with code: `parts` says it; otherwise `gives` and `needs`
  std::vector<Part> parts;
  std::vector<Give> gives;  // what the outside relies on
  std::vector<Need> needs;  // what nothing inside meets
  int all = 0, marked = 0;         // parts inside, those with a formula
  std::vector<std::string> stale;  // the ids of those behind their code
};
// A block that is not there gives an empty sheet.
Sheet sheet_of(const Book& b, std::string_view scope);

}  // namespace kk::guarantees
