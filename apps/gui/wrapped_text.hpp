#pragma once
// A text and how it is shown in a field that cannot wrap lines by itself (wrap_input.hpp): with line breaks
// of its own ("soft" breaks) that are not in the text and are put in again after every edit. No window needed.
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace kk::gui::ui {

class WrappedText {
 public:
  // The byte offsets of a text where a line starts without a line break in the text.
  using Breaks = std::function<std::vector<std::size_t>(std::string_view)>;
  struct Cursor {
    std::size_t at = 0, sel_a = 0, sel_b = 0;
  };
  void set(std::string text, const Breaks& breaks);
  [[nodiscard]] const std::string& text() const { return text_; }
  [[nodiscard]] const std::string& shown() const { return shown_; }
  // The field now holds `now` (edited by the user, or as it was with another width). True when shown()
  // is not `now` any more; the cursor and the selection are moved along.
  bool update(std::string_view now, Cursor& c, const Breaks& breaks);
  // The text behind bytes [a, b) of shown(), for the clipboard.
  [[nodiscard]] std::string part(std::size_t a, std::size_t b) const;
  [[nodiscard]] int lines() const;

 private:
  void show(const Breaks& breaks);
  std::string text_, shown_;
  std::vector<std::size_t> soft_;  // offsets of the soft breaks in shown_
  std::size_t cursor_ = 0;         // in shown_, as of the last update
};

}  // namespace kk::gui::ui
