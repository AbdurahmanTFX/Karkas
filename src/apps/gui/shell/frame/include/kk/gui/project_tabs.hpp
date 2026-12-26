#pragma once
// The projects open in the window (docs/adr/0111): a strip of tabs under the menu. Everything under it belongs to the one in front; the others
// go on with their work. With one project there is no strip.
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kk/gui/icons.hpp"

namespace kk::gui {

struct ProjectTab {
  std::string id;    // the same as long as it is open
  std::string name;
  std::string tip;   // where it lies
  Icon icon = Icon::Folder;
  bool busy = false;  // an agent, a build or a program is at work there
};

struct TabAct {
  enum Kind { Show, Close, Another } kind = Show;
  std::size_t at = 0;
};

// A tab opened out of the one with the id `from` stands right after it, any other at the end. The place it got.
template <class T>
std::size_t put_tab(std::vector<T>& open, T tab, const std::string& from) {
  std::size_t at = 0;
  while (at < open.size() && open[at].id() != from) ++at;
  if (at < open.size()) ++at;
  open.insert(open.begin() + static_cast<std::ptrdiff_t>(at), std::move(tab));
  return at;
}

class ProjectTabs {
 public:
  // Draws the strip; `shown`: the tab in front, tabs.size() = the start page. What was asked for, once.
  std::optional<TabAct> draw(const std::vector<ProjectTab>& tabs, std::size_t shown);
  // Closes a tab as its cross does: one that is at work is asked about first.
  void close(std::string id) { asked_ = std::move(id); }

 private:
  std::string asked_;    // to be closed
  std::string doubted_;  // the question about it is open
};

}  // namespace kk::gui
