#include "kk/gui/palette.hpp"

#include <algorithm>

#include "kk/base/text.hpp"
#include "kk/project/notes.hpp"

namespace kk::gui {

namespace {

bool breaks(char c) { return c == ' ' || c == '.' || c == '_' || c == '/' || c == '-' || c == ':'; }

// One word in one text: where it starts decides.
int word_score(std::string_view word, std::string_view text) {
  int best = 0;
  for (auto at = text.find(word); at != std::string_view::npos; at = text.find(word, at + 1)) {
    int s = at == 0 ? 100 : breaks(text[at - 1]) ? 80 : 40;
    const std::size_t end = at + word.size();
    if (end == text.size() || breaks(text[end])) s += 15;  // the whole word
    best = std::max(best, s);
  }
  if (best > 0 || word.size() < 3) return best;
  // Its letters in order, close together.
  std::size_t i = 0;
  std::size_t first = 0;
  for (std::size_t k = 0; k < text.size() && i < word.size(); ++k) {
    if (text[k] != word[i]) continue;
    if (i == 0) first = k;
    if (++i == word.size()) return k - first + 1 <= word.size() * 3 ? 12 : 0;
  }
  return 0;
}

}  // namespace

int palette_score(std::string_view query, const std::string& text, const std::string& detail) {
  const std::string t = project::fold_title(text);
  const std::string d = project::fold_title(detail);
  int sum = 0;
  for (const auto& raw : base::split(project::fold_title(query), ' ')) {
    const auto word = base::trim(raw);
    if (word.empty()) continue;
    // Every word has to be somewhere; in the detail whole words only, or every long text would fit.
    const int in_text = word_score(word, t);
    const int in_detail = d.find(word) != std::string::npos ? 10 : 0;
    if (in_text == 0 && in_detail == 0) return 0;
    sum += std::max(in_text, in_detail);
  }
  // Of two that fit alike the shorter one.
  return sum == 0 ? 0 : std::max(1, sum * 4 - static_cast<int>(std::min<std::size_t>(t.size(), 60)) / 4);
}

std::vector<std::size_t> palette_find(std::string_view query, const std::vector<PaletteItem>& items, std::size_t limit) {
  std::vector<std::size_t> out;
  if (base::trim(query).empty()) {
    for (std::size_t i = 0; i < items.size() && out.size() < limit; ++i) {
      if (items[i].kind == PaletteItem::Kind::Command) out.push_back(i);
    }
    return out;
  }
  std::vector<std::pair<int, std::size_t>> hits;
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (int s = palette_score(query, items[i].text, items[i].detail); s > 0) hits.emplace_back(-s, i);
  }
  std::stable_sort(hits.begin(), hits.end());
  for (std::size_t i = 0; i < hits.size() && i < limit; ++i) out.push_back(hits[i].second);
  return out;
}

}  // namespace kk::gui
