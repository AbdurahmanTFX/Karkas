// A dialog whose height is its content's: what comes later is shown whole too (widgets.hpp, dialog_size and dialog_keep_inside).
#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <functional>

#include "kk/gui/dialog_fit.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/test/screen.hpp"

using namespace kk;

namespace {

struct Dialog {
  test::Screen screen{ImVec2(1000, 800)};
  std::function<void()> content;
  void frames(int n) {
    for (int i = 0; i < n; ++i) {
      (void)screen.frame(900, [this] {
        if (!ImGui::IsPopupOpen("dialog")) ImGui::OpenPopup("dialog");
        gui::ui::dialog_size(ImVec2(30, 0), ImVec2(18, 0));
        if (!ImGui::BeginPopupModal("dialog", nullptr, ImGuiWindowFlags_NoSavedSettings)) return;
        gui::ui::dialog_keep_inside();
        content();
        ImGui::EndPopup();
      });
    }
  }
  [[nodiscard]] static const ImGuiWindow& window() { return *ImGui::FindWindowByName("dialog"); }
  void list(int rows) {  // as the library's: a child as high as its rows
    content = [rows] {
      if (ImGui::BeginChild("rows", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY)) {
        for (int i = 0; i < rows; ++i) ImGui::Button("a row");
      }
      ImGui::EndChild();
      ImGui::Button("Close");
    };
  }
};

}  // namespace

TEST_CASE("dialog: a list in it is shown whole as soon as it opens") {
  Dialog d;
  d.list(12);
  d.frames(6);
  CHECK(d.window().ScrollMax.y == 0.0f);
  const float all = d.window().Size.y;
  CHECK(all > 12 * ImGui::GetFrameHeight());
  CHECK(d.window().Pos.y + all * 0.5f == doctest::Approx(400).epsilon(0.02));  // in the middle still
}

TEST_CASE("dialog: it grows with what comes later, and gets smaller when that goes") {
  Dialog d;
  d.list(1);
  d.frames(6);
  const float small = d.window().Size.y;
  d.list(15);
  d.frames(6);
  CHECK(d.window().ScrollMax.y == 0.0f);
  CHECK(d.window().Size.y > small + 10 * ImGui::GetFrameHeight());
  d.list(1);
  d.frames(6);
  CHECK(d.window().Size.y == doctest::Approx(small));
}

TEST_CASE("dialog: more than the window can show is scrolled, the dialog stays on the window") {
  Dialog d;
  d.list(200);
  d.frames(6);
  CHECK(d.window().Size.y == doctest::Approx(800 * gui::kDialogShare).epsilon(0.01));
  CHECK(d.window().ScrollMax.y > 0.0f);
  CHECK(d.window().Pos.y >= 0.0f);
}

TEST_CASE("dialog: one that the person only made wider still has the height of what is in it") {
  Dialog d;
  d.list(1);
  d.frames(6);
  auto& io = ImGui::GetIO();
  const auto& w = d.window();
  const float wide = w.Size.x;
  const ImVec2 edge(w.Pos.x + w.Size.x, w.Pos.y + w.Size.y * 0.5f);
  io.AddMousePosEvent(edge.x, edge.y);
  d.frames(2);
  io.AddMouseButtonEvent(0, true);
  d.frames(2);
  io.AddMousePosEvent(edge.x + 80, edge.y);
  d.frames(2);
  io.AddMouseButtonEvent(0, false);
  d.frames(2);
  REQUIRE(w.Size.x > wide + 40);
  d.list(15);
  d.frames(6);
  CHECK(w.ScrollMax.y == 0.0f);
}

TEST_CASE("dialog: a height the person gave it stays") {
  Dialog d;
  d.list(12);
  d.frames(6);
  auto& io = ImGui::GetIO();
  const auto& w = d.window();
  const ImVec2 edge(w.Pos.x + w.Size.x * 0.5f, w.Pos.y + w.Size.y);
  io.AddMousePosEvent(edge.x, edge.y);
  d.frames(2);
  io.AddMouseButtonEvent(0, true);
  d.frames(2);
  io.AddMousePosEvent(edge.x, edge.y - 100);
  d.frames(2);
  io.AddMouseButtonEvent(0, false);
  const float given = w.Size.y;
  d.frames(6);
  CHECK(given < edge.y - w.Pos.y - 50);
  CHECK(w.Size.y == doctest::Approx(given));
}
