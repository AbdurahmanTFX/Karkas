#pragma once
// How the project is built, run and tested (docs/adr/0082, 0129): its languages and its kind of build as lists to choose from, the commands that
// come with them, which may be changed by hand.
#include <map>
#include <string>

#include "kk/base/error.hpp"
#include "kk/gui/project_info.hpp"

namespace kk::gui {

class AiLink;
class State;

class BuildPage {
 public:
  BuildPage(State& s, AiLink& ai) : s_(s), ai_(ai) {}
  // `p` is read again after each change.
  void draw(ProjectInfo& p);

 private:
  void choose(ProjectInfo& p);
  void commands(ProjectInfo& p);
  // One command: typed in, it is written to karkas.toml when it loses the focus or on Enter.
  void field(ProjectInfo& p, const std::string& section, const std::string& key, const std::string& value, const std::string& note, const std::string& hint);
  void done(ProjectInfo& p, const VoidResult& r, const std::string& what);

  State& s_;
  AiLink& ai_;
  std::map<std::string, std::string> typed_;  // the commands while they are typed in, by section and key
  std::string said_;                          // of the last change: its error, or what was written
  bool failed_ = false;
};

}  // namespace kk::gui
