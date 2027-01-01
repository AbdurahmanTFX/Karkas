#pragma once
// A hand that chooses from the lists of kk/gui/choice.hpp, for the tests of the window.
#include <imgui.h>
#include <imgui_internal.h>

#include <string>

#include "kk/test/screen.hpp"

namespace kk::test {

// Clicks the button of the list at `at`.
template <class Page>
void open_list(Screen& screen, ImVec2 at, Page&& page) {
  (void)screen.frame(880, page);
  screen.click(at, 880, page);
  (void)screen.frame(880, page);
}

// The n-th row of the open list that has no field to search in.
template <class Page>
void pick_row(Screen& screen, int n, Page&& page) {
  const auto& stack = ImGui::GetCurrentContext()->OpenPopupStack;
  if (stack.empty() || stack.back().Window == nullptr) return;
  const auto* w = stack.back().Window;
  const float line = ImGui::GetTextLineHeightWithSpacing();
  screen.click(ImVec2(w->Pos.x + w->WindowPadding.x + 30, w->Pos.y + w->WindowPadding.y + line * (static_cast<float>(n) + 0.4f)), 880, page);
}

// Types into the field of the open list and clicks the first row that is left.
template <class Page>
void pick_found(Screen& screen, const std::string& typed, Page&& page) {
  ImGui::GetIO().AddInputCharactersUTF8(typed.c_str());
  for (int i = 0; i < 3; ++i) (void)screen.frame(880, page);
  for (const auto* w : ImGui::GetCurrentContext()->Windows) {
    if (!w->Active || std::string(w->Name).find("##options") == std::string::npos) continue;
    screen.click(ImVec2(w->Pos.x + 30, w->Pos.y + w->WindowPadding.y + ImGui::GetTextLineHeight() * 0.5f), 880, page);
    return;
  }
}

}  // namespace kk::test
