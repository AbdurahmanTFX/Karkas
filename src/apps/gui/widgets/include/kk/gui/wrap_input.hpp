#pragma once
// A text field of many lines that wraps long ones, like the message box of a chat in a browser (docs/adr/0071):
// Dear ImGui 1.91 scrolls a long line sideways instead.
#include <imgui.h>

#include <cstddef>
#include <string>

#include "kk/gui/wrapped_text.hpp"

namespace kk::gui::ui {

// The field. Enter sends (true is returned), Shift+Enter and Ctrl+Enter start a new line. `hint` stands in it while it is empty,
// wrapped like the text.
class WrapInput {
 public:
  bool draw(const char* id, float width, int max_lines, const char* hint);
  // Its height when drawn `width` wide: that of the text, but not less than the hint takes, or it would jump at the first letter.
  float height(float width, int max_lines, const char* hint);
  [[nodiscard]] const std::string& text() const { return t_.text(); }
  void set(std::string text);  // the cursor goes to its end when the field gets the focus again
  [[nodiscard]] bool active() const { return active_; }

 private:
  static int callback(ImGuiInputTextCallbackData* d);
  [[nodiscard]] WrappedText::Breaks breaks(float width) const;
  void fit(float width, int max_lines);

  WrappedText t_;
  std::string buf_;
  float width_ = 0;  // the lines are wrapped for
  bool active_ = false;
  bool to_end_ = false;
  std::size_t sel_a_ = 0, sel_b_ = 0;
};

}  // namespace kk::gui::ui
