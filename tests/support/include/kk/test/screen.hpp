#pragma once
// What the window would show, in numbers: ImGui draws into memory, no window is opened. For the blocks of the window,
// which know ImGui and the look.
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <map>
#include <string>
#include <utility>
#include <vector>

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

  // The text a person sees in a frame, read from the letters that were drawn: words() knows only what widgets of ImGui say, not what a panel
  // writes onto its surface itself. Each piece of text is a line.
  template <class Page>
  std::string seen(float width, Page&& page) {
    (void)frame(width, std::forward<Page>(page));
    std::map<std::pair<float, float>, std::pair<ImFont*, const ImFontGlyph*>> letters;  // by their place in the picture of the fonts
    for (auto* f : ImGui::GetIO().Fonts->Fonts) {
      for (const auto& g : f->Glyphs) letters.try_emplace({g.U0, g.V0}, f, &g);
    }
    std::string out;
    places_.clear();
    float pen = -FLT_MAX, base = -FLT_MAX;
    for (const auto* list : ImGui::GetDrawData()->CmdLists) {
      const auto& v = list->VtxBuffer;
      for (int i = 0; i + 3 < v.Size; ++i) {
        const auto it = letters.find({v[i].uv.x, v[i].uv.y});
        if (it == letters.end() || v[i + 2].uv.x != it->second.second->U1 || v[i + 2].uv.y != it->second.second->V1) continue;
        const auto& [font, g] = it->second;
        const float scale = (v[i + 2].pos.y - v[i].pos.y) / (g->Y1 - g->Y0), x = v[i].pos.x - g->X0 * scale, y = v[i].pos.y - g->Y0 * scale;
        const float space = font->FindGlyph(' ')->AdvanceX * scale, gap = x - pen;
        if (std::abs(y - base) > 1.5f || gap < -1.5f || gap > space * 2.5f) {
          out += '\n';
          places_.emplace_back(out.size(), ImVec2(x, (v[i].pos.y + v[i + 2].pos.y) * 0.5f));
        }
        else if (gap > space * 0.5f) out += ' ';
        char letter[5];
        out += ImTextCharToUtf8(letter, g->Codepoint);
        pen = x + g->AdvanceX * scale;
        base = y;
        i += 3;
      }
    }
    seen_ = out;
    return out;
  }
  // Where the line that begins with `text` stood in the last seen(); outside of the screen when there was none.
  [[nodiscard]] ImVec2 place(const std::string& text) const {
    for (const auto& [from, at] : places_) {
      if (seen_.compare(from, text.size(), text) == 0) return ImVec2(at.x + 4, at.y);
    }
    return ImVec2(-1000, -1000);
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

 private:
  std::string seen_;
  std::vector<std::pair<std::size_t, ImVec2>> places_;  // each line of it: where it begins in the text, and on the screen
};

}  // namespace kk::test
