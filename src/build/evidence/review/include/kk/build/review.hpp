#pragma once
// A change of a project for whoever has to say yes to it (docs/adr/0095): first what it guarantees differently, what stands
// behind each line and who relied on it, then the code that changed and nobody said anything about.
#include <filesystem>
#include <string>
#include <vector>

#include "kk/build/coverage.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"

namespace kk::build {

struct Review {
  struct Proof {
    std::string test;
    char state = '?';  // + passes on this code, - fails on it, ? was not run on this code
  };
  struct Line {
    char sign = '~';                  // + new, - gone, ~ says something else, ! its code changed and nobody looked at it since
    std::string ref;                  // "lib.fse:table.G1"
    std::string before, after;        // the claims
    std::string trust;                // code | requirement | test | human
    std::vector<Proof> tests;
    double kill = -1;                 // the share of small wrong changes the tests notice, -1: not measured
    std::vector<std::string> relied;  // needs of other parts it meets, or met: "lib.read:frame.A1"
  };
  struct Trust {
    std::string ref, claim, before, after;  // the same claim, somebody or something else stands behind it now
  };
  std::vector<Line> lines;                         // gone, changed, unconfirmed, new
  std::vector<guarantees::Delta::Open> open;       // needs nobody meets any more, or new ones
  std::vector<std::string> shaken;                 // guarantees that rest on these needs
  std::vector<std::string> scopes;                 // blocks and groups that say something else to the outside
  std::vector<Trust> trust;
  std::vector<std::string> beside;                 // parts with changed code that is evidence of nothing they say
  std::vector<std::string> silent;                 // parts with changed code that say no guarantee
  std::vector<std::string> words;                  // "@full: no room is left", of the words of the claims
  int functions = 0, parts = 0;                    // what code changed
  int tests = 0;                                   // tests that run the changed code
  std::vector<std::string> failing, old;           // of these: fail on it, were not run on it
  bool measured = false;                           // it is known which test runs what
  bool formulas = false;                           // the project says guarantees at all
};
// `map`: what karkas spec tests left; `root`: where the files of `after` lie.
Review review_of(const guarantees::Assembly& before, const guarantees::Assembly& after, const TestMap& map, const std::filesystem::path& root);
std::string to_text(const Review& r);
// For the description of a pull request; begins with a heading.
std::string to_markdown(const Review& r);

}  // namespace kk::build
