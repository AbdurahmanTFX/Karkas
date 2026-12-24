// A drag of a corner changes both sizes: of a free window, and of docked panels where their borders meet (ADR 0071).
#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <initializer_list>

#include "kk/gui/anim.hpp"
#include "kk/gui/corners.hpp"

namespace corners = kk::gui::corners;

namespace {

constexpr ImGuiID kSpace = 0x77;

struct Screen {
  bool docked = false;
  ImGuiWindowFlags flags = 0;
  ImGuiMouseCursor cursor = ImGuiMouseCursor_Arrow;

  Screen() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1000, 700);
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigWindowsResizeFromEdges = true;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;
    ImGui::GetStyle().DockingSeparatorSize = 1;
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
  }
  ~Screen() {
    kk::gui::anim::shutdown();
    ImGui::DestroyContext();
  }

  void frame() {
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    kk::gui::anim::begin_frame(true);
    corners::begin_frame(true);
    if (docked) {
      if (ImGui::DockBuilderGetNode(kSpace) == nullptr) build();
      ImGui::DockSpaceOverViewport(kSpace);
      for (const char* name : {"left", "top", "bottom", "right"}) {
        ImGui::Begin(name);
        ImGui::End();
      }
    } else {
      ImGui::SetNextWindowPos(ImVec2(300, 200), ImGuiCond_Once);
      ImGui::SetNextWindowSize(ImVec2(400, 300), ImGuiCond_Once);
      ImGui::Begin("free", nullptr, flags);
      ImGui::End();
    }
    cursor = ImGui::GetMouseCursor();
    ImGui::Render();
  }
  // left | (top over bottom) | right, the middle one the larger
  static void build() {
    ImGui::DockBuilderAddNode(kSpace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(kSpace, ImVec2(1000, 700));
    ImGuiID rest = kSpace;
    const ImGuiID left = ImGui::DockBuilderSplitNode(rest, ImGuiDir_Left, 0.2f, nullptr, &rest);
    const ImGuiID right = ImGui::DockBuilderSplitNode(rest, ImGuiDir_Right, 0.25f, nullptr, &rest);
    const ImGuiID bottom = ImGui::DockBuilderSplitNode(rest, ImGuiDir_Down, 0.3f, nullptr, &rest);
    ImGui::DockBuilderDockWindow("left", left);
    ImGui::DockBuilderDockWindow("right", right);
    ImGui::DockBuilderDockWindow("bottom", bottom);
    ImGui::DockBuilderDockWindow("top", rest);
    ImGui::DockBuilderFinish(kSpace);
  }
  void move(float x, float y) {
    ImGui::GetIO().AddMousePosEvent(x, y);
    frame();
    frame();
  }
  void button(bool down) {
    ImGui::GetIO().AddMouseButtonEvent(0, down);
    frame();
  }
  void drag(ImVec2 from, ImVec2 to) {
    move(from.x, from.y);
    button(true);
    move((from.x + to.x) * 0.5f, (from.y + to.y) * 0.5f);
    move(to.x, to.y);
    button(false);
    frame();
  }
  static ImRect rect(const char* name) { return ImGui::FindWindowByName(name)->Rect(); }
};

void check_rect(const ImRect& r, float x0, float y0, float x1, float y1) {
  CHECK(r.Min.x == doctest::Approx(x0).epsilon(0.002));
  CHECK(r.Min.y == doctest::Approx(y0).epsilon(0.002));
  CHECK(r.Max.x == doctest::Approx(x1).epsilon(0.002));
  CHECK(r.Max.y == doctest::Approx(y1).epsilon(0.002));
}

}  // namespace

TEST_CASE("a free window is pulled by any of its corners, the opposite one stays") {
  for (bool right : {false, true}) {
    for (bool bottom : {false, true}) {
      CAPTURE(right);
      CAPTURE(bottom);
      Screen s;
      for (int i = 0; i < 4; ++i) s.frame();
      check_rect(Screen::rect("free"), 300, 200, 700, 500);
      const ImVec2 at(right ? 699.0f : 301.0f, bottom ? 499.0f : 201.0f);
      s.move(at.x, at.y);
      CHECK(s.cursor == (right == bottom ? ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeNESW));
      s.drag(at, ImVec2(at.x + 60, at.y - 40));
      check_rect(Screen::rect("free"), right ? 300 : 360, bottom ? 200 : 160, right ? 760 : 700, bottom ? 460 : 500);
    }
  }
}

TEST_CASE("a window pulled too far keeps its least size and stays inside") {
  Screen s;
  for (int i = 0; i < 4; ++i) s.frame();
  s.drag(ImVec2(301, 201), ImVec2(950, 680));
  auto r = Screen::rect("free");
  CHECK(r.Max.x == doctest::Approx(700));
  CHECK(r.Max.y == doctest::Approx(500));
  CHECK(r.GetWidth() >= ImGui::GetStyle().WindowMinSize.x);
  CHECK(r.GetHeight() >= ImGui::GetStyle().WindowMinSize.y);
  s.drag(ImVec2(r.Min.x + 1, r.Min.y + 1), ImVec2(-50, -50));
  check_rect(Screen::rect("free"), 0, 0, 700, 500);
}

TEST_CASE("a corner is not taken from a window of a fixed size") {
  Screen s;
  s.flags = ImGuiWindowFlags_NoResize;
  for (int i = 0; i < 4; ++i) s.frame();
  s.drag(ImVec2(301, 499), ImVec2(250, 560));
  check_rect(Screen::rect("free"), 300, 200, 700, 500);
}

TEST_CASE("a drag that began elsewhere does not take a corner on its way") {
  Screen s;
  for (int i = 0; i < 4; ++i) s.frame();
  s.move(100, 100);
  s.button(true);
  s.move(301, 201);
  CHECK(s.cursor == ImGuiMouseCursor_Arrow);
  s.move(250, 150);
  s.button(false);
  check_rect(Screen::rect("free"), 300, 200, 700, 500);
}

TEST_CASE("where the borders of docked panels meet one drag moves both of them") {
  Screen s;
  s.docked = true;
  for (int i = 0; i < 4; ++i) s.frame();
  const auto left = Screen::rect("left"), top = Screen::rect("top"), bottom = Screen::rect("bottom"), right = Screen::rect("right");
  REQUIRE(left.Max.x < top.Min.x + 2);
  REQUIRE(top.Max.y < bottom.Min.y + 2);

  // The left corner of the middle: beside "left", between "top" and "bottom".
  s.move(left.Max.x, top.Max.y);
  CHECK(s.cursor == ImGuiMouseCursor_ResizeAll);
  s.drag(ImVec2(left.Max.x, top.Max.y), ImVec2(left.Max.x + 70, top.Max.y - 90));
  auto l = Screen::rect("left"), t = Screen::rect("top"), b = Screen::rect("bottom"), r = Screen::rect("right");
  CHECK(l.Max.x == doctest::Approx(left.Max.x + 70).epsilon(0.005));
  CHECK(t.Min.x == doctest::Approx(top.Min.x + 70).epsilon(0.005));
  CHECK(b.Min.x == doctest::Approx(bottom.Min.x + 70).epsilon(0.005));
  CHECK(t.Max.y == doctest::Approx(top.Max.y - 90).epsilon(0.005));
  CHECK(b.Min.y == doctest::Approx(bottom.Min.y - 90).epsilon(0.005));
  CHECK(r.Min.x == doctest::Approx(right.Min.x));  // does not touch the moved border: it stays

  // The right one, and the sizes hold when nothing is pulled.
  s.drag(ImVec2(t.Max.x, t.Max.y), ImVec2(t.Max.x - 50, t.Max.y + 40));
  for (int i = 0; i < 3; ++i) s.frame();
  const auto l2 = Screen::rect("left"), t2 = Screen::rect("top"), r2 = Screen::rect("right");
  CHECK(r2.Min.x == doctest::Approx(r.Min.x - 50).epsilon(0.005));
  CHECK(t2.Max.y == doctest::Approx(t.Max.y + 40).epsilon(0.005));
  CHECK(l2.Max.x == doctest::Approx(l.Max.x));
}

TEST_CASE("away from the meeting place a border moves alone") {
  Screen s;
  s.docked = true;
  for (int i = 0; i < 4; ++i) s.frame();
  const auto left = Screen::rect("left"), top = Screen::rect("top");
  s.drag(ImVec2(left.Max.x, 200), ImVec2(left.Max.x + 60, 260));
  CHECK(Screen::rect("left").Max.x == doctest::Approx(left.Max.x + 60).epsilon(0.01));
  CHECK(Screen::rect("top").Max.y == doctest::Approx(top.Max.y));
}

TEST_CASE("panels pulled together keep their least size") {
  Screen s;
  s.docked = true;
  for (int i = 0; i < 4; ++i) s.frame();
  const auto left = Screen::rect("left"), top = Screen::rect("top");
  s.drag(ImVec2(left.Max.x, top.Max.y), ImVec2(995, 695));
  for (const char* name : {"left", "top", "bottom", "right"}) {
    CAPTURE(name);
    CHECK(Screen::rect(name).GetWidth() >= ImGui::GetStyle().WindowMinSize.x - 1);
    CHECK(Screen::rect(name).GetHeight() >= ImGui::GetStyle().WindowMinSize.y - 1);
  }
}
