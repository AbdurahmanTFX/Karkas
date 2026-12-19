// Windows of the desktop on Wayland (ADR 0032, ADR 0080): a popup, menu or tooltip never becomes a window of the
// desktop of its own. ImGui gives one to a popup that leaves the window it was opened in for a single frame, and
// in a window other than the main one it never merges back: on a tiling desktop every such menu was a new tile.
#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <map>
#include <string>

#include "kk/gui/desktop_size.hpp"
#include "kk/gui/imgui_patch.hpp"

namespace {

// The platform of the windows of the desktop as viewports.cpp makes it on Wayland: positions only ImGui knows,
// and every window a monitor of its own.
struct Desktop {
  static inline std::map<ImGuiID, ImVec2> pos, size;

  Desktop() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1000, 700);
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_ViewportsEnable;
    io.BackendFlags |= ImGuiBackendFlags_PlatformHasViewports | ImGuiBackendFlags_RendererHasViewports;
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    ImGui::GetMainViewport()->PlatformHandle = this;
    auto& pio = ImGui::GetPlatformIO();
    pio.Platform_CreateWindow = [](ImGuiViewport* vp) {
      pos[vp->ID] = vp->Pos;
      size[vp->ID] = vp->Size;
    };
    pio.Platform_DestroyWindow = [](ImGuiViewport*) {};
    pio.Platform_ShowWindow = [](ImGuiViewport*) {};
    pio.Platform_GetWindowPos = [](ImGuiViewport* vp) { return vp == ImGui::GetMainViewport() ? ImVec2(0, 0) : pos[vp->ID]; };
    pio.Platform_SetWindowPos = [](ImGuiViewport* vp, ImVec2 p) { pos[vp->ID] = p; };
    pio.Platform_GetWindowSize = [](ImGuiViewport* vp) { return vp == ImGui::GetMainViewport() ? ImGui::GetIO().DisplaySize : size[vp->ID]; };
    pio.Platform_SetWindowSize = [](ImGuiViewport* vp, ImVec2 s) { size[vp->ID] = s; };
    pio.Platform_GetWindowFocus = [](ImGuiViewport*) { return false; };
    pio.Platform_GetWindowMinimized = [](ImGuiViewport*) { return false; };
    pio.Platform_SetWindowTitle = [](ImGuiViewport*, const char*) {};
  }
  ~Desktop() {
    ImGui::DestroyContext();
    pos.clear();
    size.clear();
  }

  // Every window of the desktop is a monitor of its own (viewports::before_new_frame).
  static void monitors() {
    auto& pio = ImGui::GetPlatformIO();
    pio.Monitors.resize(0);
    for (ImGuiViewport* vp : pio.Viewports) {
      ImGuiPlatformMonitor m;
      const bool main = vp == ImGui::GetMainViewport();
      m.MainPos = m.WorkPos = main ? ImVec2(0, 0) : vp->Pos;
      m.MainSize = m.WorkSize = main ? ImGui::GetIO().DisplaySize : vp->Size;
      if (m.MainSize.x > 0 && m.MainSize.y > 0) pio.Monitors.push_back(m);
    }
  }

  // One frame: a tile sent out to the desktop at 2000,0 (300 x 400); `inside` draws into it.
  template <class F>
  void frame(F inside) {
    monitors();
    ImGui::NewFrame();
    ImGuiWindowClass wc;
    wc.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge;
    ImGui::SetNextWindowClass(&wc);
    ImGui::SetNextWindowPos(ImVec2(2000, 0), ImGuiCond_Once);
    ImGui::SetNextWindowSize(ImVec2(300, 400), ImGuiCond_Once);
    ImGui::Begin("tile", nullptr, ImGuiWindowFlags_NoTitleBar);
    inside();
    ImGui::End();
    ImGui::Render();
    ImGui::UpdatePlatformWindows();
  }

  // A menu taller than the tile, opened by a click at its right edge.
  void menu(bool open) {
    frame([&] {
      if (open) {
        ImGui::GetIO().MousePos = ImVec2(2290, 380);
        ImGui::OpenPopup("menu");
      }
      if (ImGui::BeginPopup("menu")) {
        for (int i = 0; i < 40; ++i) ImGui::Selectable(("an item of the menu " + std::to_string(i)).c_str());
        ImGui::EndPopup();
      }
    });
  }

  static ImGuiWindow* popup() {
    for (ImGuiWindow* w : GImGui->Windows) {
      if (w->Active && (w->Flags & ImGuiWindowFlags_Popup) != 0) return w;
    }
    return nullptr;
  }
};

}  // namespace

TEST_CASE("popups: on Wayland a menu stays in the window of the desktop that opened it (ADR 0080)") {
  Desktop d;
  kk_imgui_stay_in_their_window = true;
  d.frame([] {});
  d.frame([] {});
  REQUIRE(ImGui::GetPlatformIO().Viewports.Size == 2);  // the main window and the tile
  ImGuiViewport* tile = ImGui::GetPlatformIO().Viewports[1];

  d.menu(true);
  for (int i = 0; i < 4; ++i) d.menu(false);
  ImGuiWindow* p = Desktop::popup();
  REQUIRE(p != nullptr);
  CHECK(p->Viewport == tile);
  CHECK_FALSE(p->ViewportOwned);
  CHECK(ImGui::GetPlatformIO().Viewports.Size == 2);  // no window of the desktop for the menu
  // Inside the tile: moved in, and no taller than it.
  CHECK(p->Pos.x >= tile->Pos.x);
  CHECK(p->Pos.y >= tile->Pos.y);
  CHECK(p->Pos.x + p->Size.x <= tile->Pos.x + tile->Size.x);
  CHECK(p->Pos.y + p->Size.y <= tile->Pos.y + tile->Size.y);
  kk_imgui_stay_in_their_window = false;
}

TEST_CASE("popups: without the switch ImGui gives such a menu a window of the desktop (ADR 0080)") {
  Desktop d;
  kk_imgui_stay_in_their_window = false;
  d.frame([] {});
  d.frame([] {});
  d.menu(true);
  for (int i = 0; i < 4; ++i) d.menu(false);
  ImGuiWindow* p = Desktop::popup();
  REQUIRE(p != nullptr);
  CHECK(p->ViewportOwned);  // what a tiling compositor showed as a new tile
  CHECK(ImGui::GetPlatformIO().Viewports.Size == 3);
}

TEST_CASE("windows of the desktop: a tile takes the size the compositor gave its window, also when the event was left out (T-0008)") {
  Desktop d;
  for (int i = 0; i < 3; ++i) d.frame([] {});
  auto* tile = ImGui::FindWindowByName("tile");
  REQUIRE(tile != nullptr);
  REQUIRE(tile->Viewport != ImGui::GetMainViewport());
  ImGuiViewport& vp = *tile->Viewport;
  CHECK_FALSE(kk::gui::take_desktop_size(vp, Desktop::size[vp.ID]));  // the same: nothing to do
  Desktop::size[vp.ID] = ImVec2(640, 520);                             // tiled, and no event of it
  CHECK(kk::gui::take_desktop_size(vp, Desktop::size[vp.ID]));
  for (int i = 0; i < 3; ++i) {
    d.frame([] {});
    CHECK(tile->Size.x == 640.0f);
    CHECK(tile->Size.y == 520.0f);
  }
  CHECK(Desktop::size[vp.ID].x == 640.0f);  // and ImGui does not ask for the old one again
  // A window that is being made or hidden has no size to take.
  CHECK_FALSE(kk::gui::take_desktop_size(vp, ImVec2(0, 0)));
}
