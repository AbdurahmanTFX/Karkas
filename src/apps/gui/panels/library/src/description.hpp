#pragma once
// The block somebody needs, line by line as it is typed (docs/adr/0103).
#include <string>
#include <vector>

#include "kk/shop/wanted.hpp"

namespace kk::gui {

struct Description {
  std::string words;
  std::vector<std::string> functions{std::string()}, gives{std::string()};  // the last line is empty: the next one is typed there
  shop::Filter filter;

  [[nodiscard]] shop::Wanted wanted() const;  // without the empty lines
  [[nodiscard]] bool needs(const std::string& give) const;
  void need(const std::string& give, bool on);  // "cache.G3", ticked where its block is shown
  void clear();                                 // the filter stays
};

// One empty line at the end. Others that were emptied go once nobody types in them any more: the lines below would move away under the
// cursor.
void tidy(std::vector<std::string>& lines, bool typing);

}  // namespace kk::gui
