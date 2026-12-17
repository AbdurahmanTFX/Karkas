# ADR 0080: popups stay in the window that opened them, and a panel comes back from its own window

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

A panel sent out as a window of the desktop could be brought back only from the Windows menu of the main window:
its window has no ImGui title bar (the window manager's is meant to be used), a tiling compositor draws none, and a
right click inside it opened nothing. Now:
- its first row (`Ui::tile_out_header`) shows its name and the button "Back into the main window" (an icon alone in
  a narrow window); a right click on the row lists the places;
- closing its window with the window manager docks the panel back instead of hiding it;
- on the virtual-positions path the windows of the desktop start at x = 16384 in ImGui's space, right of every
  window and of every spot given before (windows restored in one frame have no viewport yet), so the main window
  never covers one there when the compositor makes it larger; a window shown again (at the start, after it was
  hidden) is placed like a new one (it came back at 60,60 over the main window).

## Consequences
- apps/gui/tests/popups_test.cpp shows both: the menu without the switch gets its own window, with it stays.
- Script commands `win N`, `wclose N`, `wsize N W H`, `press`/`release`, `windows` check desktop windows headless.
- Checked headless on the virtual-positions path (KARKAS_GUI_VIRTUAL_WINDOWS=1): the button and the window
  manager's close dock the panel back; two panels restored as windows get separate spots. A headless run with
  KARKAS_GUI_LIST_WINDOWS=1 and --screenshot also writes the picture of each other window (`<screenshot>-wN.png`).
