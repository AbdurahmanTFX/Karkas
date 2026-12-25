#include "description.hpp"

#include <algorithm>

#include "kk/base/text.hpp"

namespace kk::gui {

namespace {

bool blank(const std::string& line) { return base::trim(line).empty(); }

std::vector<std::string> written(const std::vector<std::string>& lines) {
  std::vector<std::string> out;
  for (const auto& line : lines) {
    if (!blank(line)) out.emplace_back(base::trim(line));
  }
  return out;
}

}  // namespace

shop::Wanted Description::wanted() const { return {std::string(base::trim(words)), written(functions), written(gives), filter}; }

bool Description::needs(const std::string& give) const { return std::ranges::contains(gives, give); }

void Description::need(const std::string& give, bool on) {
  std::erase(gives, give);
  if (on) gives.insert(gives.end() - (gives.empty() || !blank(gives.back()) ? 0 : 1), give);
  tidy(gives, false);
}

void Description::clear() {
  words.clear();
  functions = {std::string()};
  gives = {std::string()};
}

void tidy(std::vector<std::string>& lines, bool typing) {
  if (!typing) std::erase_if(lines, blank);
  if (lines.empty() || !blank(lines.back())) lines.emplace_back();
}

}  // namespace kk::gui
