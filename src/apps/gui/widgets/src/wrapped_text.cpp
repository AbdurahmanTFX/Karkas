#include "kk/gui/wrapped_text.hpp"

#include <algorithm>
#include <utility>

namespace kk::gui::ui {

namespace {

bool continuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

}  // namespace

void WrappedText::show(const Breaks& breaks) {
  shown_.clear();
  soft_.clear();
  std::size_t from = 0;
  for (std::size_t b : breaks(text_)) {
    if (b <= from && b != 0) continue;
    if (b == 0 || b > text_.size()) continue;
    shown_.append(text_, from, b - from);
    soft_.push_back(shown_.size());
    shown_ += '\n';
    from = b;
  }
  shown_.append(text_, from, std::string::npos);
}

void WrappedText::set(std::string text, const Breaks& breaks) {
  text_ = std::move(text);
  show(breaks);
  cursor_ = shown_.size();
}

bool WrappedText::update(std::string_view now, Cursor& c, const Breaks& breaks) {
  const std::size_t was_cursor = std::exchange(cursor_, c.at);
  std::string edited(now);
  std::vector<std::size_t> soft = soft_;
  if (now != shown_) {
    // What changed: the part between the common beginning and the common end.
    std::size_t p = 0;
    const std::size_t most = std::min(now.size(), shown_.size());
    while (p < most && now[p] == shown_[p]) ++p;
    std::size_t s = 0;
    while (s < most - p && now[now.size() - 1 - s] == shown_[shown_.size() - 1 - s]) ++s;
    const std::size_t old_end = shown_.size() - s;
    soft.clear();
    bool broke = false;  // a soft break deleted, and nothing else
    for (std::size_t b : soft_) {
      if (b < p) {
        soft.push_back(b);
      } else if (b >= old_end) {
        soft.push_back(b + now.size() - shown_.size());
      } else if (old_end - p == 1 && now.size() + 1 == shown_.size()) {
        broke = true;
      }
    }
    if (broke) {
      // It is not in the text: Backspace and Delete were meant for the character next to it.
      std::size_t a = p;
      std::size_t b = p;
      if (was_cursor > p) {
        if (a > 0) --a;
        while (a > 0 && continuation(edited[a])) --a;
      } else if (b < edited.size()) {
        ++b;
        while (b < edited.size() && continuation(edited[b])) ++b;
      }
      edited.erase(a, b - a);
      for (auto& x : soft) {
        if (x >= b) x -= b - a;
      }
      c = {a, a, a};
    }
  }
  auto to_text = [&](std::size_t at) { return at - static_cast<std::size_t>(std::lower_bound(soft.begin(), soft.end(), at) - soft.begin()); };
  Cursor t{to_text(std::min(c.at, edited.size())), to_text(std::min(c.sel_a, edited.size())), to_text(std::min(c.sel_b, edited.size()))};
  for (auto it = soft.rbegin(); it != soft.rend(); ++it) edited.erase(*it, 1);
  text_ = std::move(edited);
  show(breaks);
  if (shown_ == now) {
    cursor_ = c.at;
    return false;
  }
  auto to_shown = [&](std::size_t at) {
    for (std::size_t b : soft_) {
      if (b <= at) ++at;
    }
    return at;
  };
  c = {to_shown(t.at), to_shown(t.sel_a), to_shown(t.sel_b)};
  cursor_ = c.at;
  return true;
}

std::string WrappedText::part(std::size_t a, std::size_t b) const {
  if (a > b) std::swap(a, b);
  std::string out;
  for (std::size_t i = a; i < std::min(b, shown_.size()); ++i) {
    if (!std::binary_search(soft_.begin(), soft_.end(), i)) out += shown_[i];
  }
  return out;
}

int WrappedText::lines() const { return 1 + static_cast<int>(std::count(shown_.begin(), shown_.end(), '\n')); }

}  // namespace kk::gui::ui
