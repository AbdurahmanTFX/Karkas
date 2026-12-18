# 0089 — A window nobody looks at

Status: accepted

## Context

On Wayland (Hyprland) the desktop said "Karkas is not responding" as soon as the user went to another workspace, and a tile sent out to another
workspace (ADR 0032) stood still there. Reproduced in a Hyprland of its own with the installed program: while the main window is hidden,
no frame is drawn and no event is read. The stack: `glfwSwapBuffers` -> `eglSwapBuffers` (Mesa) -> `wl_display_dispatch_queue`.

With a swap interval of 1 the swap waits until the compositor says that the last frame was shown. A surface on a hidden workspace gets no such
sign. The main window and all tiles live in one thread, so all of them stopped, and the compositor's ping stayed without an answer.

Measuring the fix showed a second thing: on Wayland the idle window drew 60 frames a second. GLFW's `glfwWaitEvents` also returns for the
compositor's answer to the last frame, the loop draws for every wake-up, and that frame is answered again. On X11 the window rests.

## Decision

1. **On Wayland the program keeps the time between frames itself**: swap interval 0, and `FramePace` (apps/gui/pace.hpp) sleeps up to one period of the
   fastest display. Wayland does not tear. X11 and Windows keep the interval of 1: their swap does not wait for a hidden window.
2. **A wake-up without news is worth no frame** within 0.1 s after the last one. News: input in ImGui's queue, a new size, a window to close or move, a
   result of a worker (`wake()`). After news frames go on at 30 a second for 0.7 s, so tooltips with a delay come up, and 5 a second while a
   text field is written in, for its caret.

3. **A tile takes the size its window has** (T-0008). ImGui's GLFW backend leaves out a new size that comes within a frame of one ImGui asked for. A tiling
   compositor answers the first size of a new window at once with its own, so a tile next to the main window kept the size it was made with and
   a black band stayed at its right and top. Before each frame the size of the window is compared with the one ImGui knows
   (`take_desktop_size`, apps/gui/desktop_size.hpp), on Wayland only.

## Consequences

Measured in a Hyprland of its own (debug build, a copy of pigs_site, blocks changing 5 times a second, or nothing happening):

| | before | after |
|---|---|---|
| main window hidden, blocks change | no frames | as many as when it is shown |
| only a tile on the shown workspace | no frames | as many as when both are shown |
| idle, 5 s | 300 frames, 21-24% of a core | under 60 frames, under 1% |

- A hidden window goes on drawing while agents work. GLFW 3.4 does not tell that a window is hidden (`suspended` of xdg_toplevel).
- The rate is taken when the program starts; a faster display connected later is drawn to at the old rate.
- The unit tests hold the two rules. That the window lives while hidden needs a compositor and was tried by hand.
