#pragma once
// What Karkas changes in Dear ImGui (cmake/PatchImguiViewports.cmake, docs/adr/0080).

// True: nothing gets a window of the desktop of its own because it does not fit the window it is drawn in. A popup,
// menu, combo list or tooltip is placed and sized inside the window that opened it. Set on Wayland
// (viewports::init), where the compositor places every window of the desktop and a tiling one made each such
// menu a new tile.
extern bool kk_imgui_stay_in_their_window;
