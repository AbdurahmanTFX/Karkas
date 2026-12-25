#include "kk/gui/wrap_input.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/gui/selectable.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/widgets.hpp"

namespace kk::gui::ui {

namespace {

constexpr std::size_t kHintLines = 3;  // at most: the panel is for the conversation

// The hint as it stands in a field with `width` of room, the last line cut when there were more.
std::vector<std::string> hint_lines(const char* hint, float width) {
  std::vector<std::string> out;
  if (hint == nullptr || width <= 8) return out;
  const std::string_view text = hint;
  for (const auto& [from, to] : wrap_lines(text, ImGui::GetFont(), ImGui::GetFontSize(), width)) {
    if (out.size() + 1 == kHintLines) {
      out.push_back(ellipsize(std::string(text.substr(from)), width));
      break;
    }
    out.emplace_back(text.substr(from, to - from));
  }
  return out;
}

}  // namespace

WrappedText::Breaks WrapInput::breaks(float width) const {
  return [width](std::string_view text) {
    std::vector<std::size_t> out;
    if (text.empty() || width <= 8) return out;
    for (const auto& [b, e] : wrap_lines(text, ImGui::GetFont(), ImGui::GetFontSize(), width)) {
      if (b > 0 && text[b - 1] != '\n') out.push_back(b);
    }
    return out;
  };
}

void WrapInput::fit(float width, int max_lines) {
  const ImVec2 pad = ImGui::GetStyle().FramePadding;
  float w = width - pad.x * 2 - 2;
  if (t_.lines() > max_lines) w -= ImGui::GetStyle().ScrollbarSize;
  if (w == width_) return;
  width_ = w;
  if (active_) return;  // the callback wraps it
  t_.set(std::string(t_.text()), breaks(width_));
  buf_ = t_.shown();
}

float WrapInput::height(float width, int max_lines, const char* hint) {
  fit(width, max_lines);
  const int least = std::max(1, static_cast<int>(hint_lines(hint, width_).size()));
  return static_cast<float>(std::clamp(t_.lines(), least, std::max(least, max_lines))) * ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.y * 2 + 1;
}

void WrapInput::set(std::string text) {
  t_.set(std::move(text), breaks(width_));
  buf_ = t_.shown();
  to_end_ = !buf_.empty();
}

int WrapInput::callback(ImGuiInputTextCallbackData* d) {
  auto& self = *static_cast<WrapInput*>(d->UserData);
  if (d->EventFlag == ImGuiInputTextFlags_CallbackResize) {
    self.buf_.resize(static_cast<std::size_t>(d->BufTextLen));
    d->Buf = self.buf_.data();
    return 0;
  }
  if (std::exchange(self.to_end_, false)) d->CursorPos = d->SelectionStart = d->SelectionEnd = d->BufTextLen;
  auto at = [](int i) { return static_cast<std::size_t>(std::max(0, i)); };
  WrappedText::Cursor c{at(d->CursorPos), at(d->SelectionStart), at(d->SelectionEnd)};
  if (self.t_.update(std::string_view(d->Buf, at(d->BufTextLen)), c, self.breaks(self.width_))) {
    const std::string shown = self.t_.shown();
    d->DeleteChars(0, d->BufTextLen);
    d->InsertChars(0, shown.data(), shown.data() + shown.size());
    d->CursorPos = static_cast<int>(c.at);
    d->SelectionStart = static_cast<int>(c.sel_a);
    d->SelectionEnd = static_cast<int>(c.sel_b);
  }
  self.sel_a_ = c.sel_a;
  self.sel_b_ = c.sel_b;
  return 0;
}

bool WrapInput::draw(const char* id, float width, int max_lines, const char* hint) {
  const float h = height(width, max_lines, hint);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const ImVec2 pad = ImGui::GetStyle().FramePadding;
  // Copied from the field: the text without the breaks that only show it.
  const ImGuiIO& io = ImGui::GetIO();
  std::string copied;
  if (active_ && io.KeyCtrl && sel_a_ != sel_b_ && (ImGui::IsKeyPressed(ImGuiKey_C) || ImGui::IsKeyPressed(ImGuiKey_X))) {
    copied = t_.part(sel_a_, sel_b_);
  }
  const bool escape = active_ && ImGui::IsKeyPressed(ImGuiKey_Escape);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
  ImGuiInputTextFlags fl = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackAlways | ImGuiInputTextFlags_CallbackResize |
                           ImGuiInputTextFlags_NoHorizontalScroll;
  if (!io.KeyShift) fl |= ImGuiInputTextFlags_CtrlEnterForNewLine;
  const bool enter = ImGui::InputTextMultiline(id, buf_.data(), buf_.capacity() + 1, ImVec2(width, h), fl, &WrapInput::callback, this);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  active_ = ImGui::IsItemActive();
  if (!copied.empty()) ImGui::SetClipboardText(copied.c_str());
  if (escape || !active_) {
    // Leaving the field keeps what was typed (Esc would bring back the text from before).
    const std::string now = buf_.c_str();
    if (!escape && now != t_.shown()) {
      WrappedText::Cursor c{now.size(), now.size(), now.size()};
      (void)t_.update(now, c, breaks(width_));
    }
    buf_ = t_.shown();
  }
  if (t_.shown().empty()) {
    float y = p.y + pad.y;
    for (const auto& line : hint_lines(hint, width_)) {
      ImGui::GetWindowDrawList()->AddText(ImVec2(p.x + pad.x, y), ImGui::GetColorU32(theme::col(theme::kTextFaint)), line.c_str());
      y += ImGui::GetFontSize();
    }
  }
  return enter;
}

}  // namespace kk::gui::ui
