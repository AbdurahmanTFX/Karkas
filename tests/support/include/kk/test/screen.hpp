#pragma once
// What the window would show, in numbers: ImGui draws into memory, no window is opened. For the blocks of the window,
// which know ImGui and the look.
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <string>
#include <utility>

#include "kk/gui/theme.hpp"

namespace kk::test {

// The box around something that was drawn.
struct Drawn {
  ImVec2 min{FLT_MAX, FLT_MAX}, max{-FLT_MAX, -FLT_MAX};
  [[nodiscard]] bool empty() const { return max.x < min.x; }
  void add(ImVec2 p) {
    min = ImVec2(std::min(min.x, p.x), std::min(min.y, p.y));
    max = ImVec2(std::max(max.x, p.x), std::max(max.y, p.y));
  }
};

class Screen {
 public:
  explicit Screen(ImVec2 size = ImVec2(900, 600)) {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = size;
    io.DeltaTime = 0.02f;
    gui::theme::load_fonts(1.0f, "");
    ImGui::GetStyle().WindowPadding = ImVec2(0, 0);
    ImGui::GetStyle().WindowBorderSize = 0;
  }
  ~Screen() { ImGui::DestroyContext(); }
  Screen(const Screen&) = delete;
  Screen& operator=(const Screen&) = delete;

  // A frame: `page` draws into a panel `width` wide at the corner of the screen. The box of all it drew, what runs out of
  // the panel and would not be seen there too (but not what runs out of a child window inside it).
  template <class Page>
  Drawn frame(float width, Page&& page) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(width, ImGui::GetIO().DisplaySize.y));
    ImGui::Begin("panel", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
    ImGui::PushClipRect(ImVec2(-10000, -10000), ImVec2(10000, 10000), false);
    std::forward<Page>(page)();
    ImGui::PopClipRect();
    ImGui::End();
    ImGui::Render();
    Drawn out;
    const auto* data = ImGui::GetDrawData();
    for (const auto* list : data->CmdLists) {
      for (const auto& v : list->VtxBuffer) out.add(v.pos);
    }
    return out;
  }

  // The words of a frame, what is scrolled away too.
  template <class Page>
  std::string words(float width, Page&& page) {
    std::string out;
    (void)frame(width, [&] {
      ImGui::LogToBuffer();
      std::forward<Page>(page)();
      out = ImGui::GetCurrentContext()->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    return out;
  }

  // The left button pressed and let go at `at`, a frame for each step.
  template <class Page>
  void click(ImVec2 at, float width, Page&& page) {
    auto& io = ImGui::GetIO();
    for (const bool down : {false, false, true, false}) {
      io.AddMousePosEvent(at.x, at.y);
      io.AddMouseButtonEvent(0, down);
      (void)frame(width, page);
    }
  }
};

}  // namespace kk::test
