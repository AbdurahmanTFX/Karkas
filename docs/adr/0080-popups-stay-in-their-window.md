# ADR 0080: popups stay in the window that opened them (Wayland)

Status: accepted (2026-12-18). Amends ADR 0032.

## Context
On a tiling Wayland compositor (Hyprland) menus, combo lists and tooltips opened in a tile sent out as a
window of the desktop opened as separate windows, i.e. as new tiles. Dear ImGui 1.91.9b gives a popup that
does not fit its host viewport for one frame (its first frame is placed at the mouse with its last size) a
viewport of its own ("late create"), and it merges windows back only into the main viewport. With the
virtual positions of ADR 0032 such a window is never right.

## Decision
A small patch of ImGui applied at configure time (cmake/PatchImguiViewports.cmake, like the GLFW patch) adds
`kk_imgui_stay_in_their_window`, set by viewports::init on the virtual-positions path:
popups and tooltips are placed inside the host viewport, auto-fit to at most its size, and no window gets a
viewport of its own by protruding. X11, Windows and macOS keep ImGui's behaviour.

## Consequences
- apps/gui/tests/popups_test.cpp shows both: the menu without the switch gets its own window, with it stays.
- Script commands `win N`, `wclose N`, `wsize N W H`, `press`/`release`, `windows` check desktop windows headless.
- Open: a tile sent out has no visible way back from inside its own window; to be done next.
