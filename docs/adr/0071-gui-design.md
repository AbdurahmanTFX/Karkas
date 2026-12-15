# 0071 — The look of karkas-gui: quiet blue-grey, outline icons, motion

Status: accepted (branch nightly)

## Context

The GUI grew panel by panel in the colors of a general code editor: greys, filled icons, the system's
font, everything changing at once. The author drew the look Karkas should have (four pictures: the logo,
the start page, the main window, the chat) and asked for it, with smooth motion where it helps.

## Decision

- **One palette** (`theme_colors.hpp`), from the back to the front: schema and code, bars, panels, cards.
  `kAccent` fills main buttons, `kAccentSoft` marks what is chosen. Green, orange and red mean good, waiting
  and wrong everywhere. Colors are named there, not written in the panels. The shapes follow the pictures, the
  colors do not: see "Why not the colors of the pictures".
- **Fonts in the binary.** Inter (interface) and JetBrains Mono (code), both under the SIL Open Font License,
  their licenses next to them in `assets/fonts`. The interface looks the same on every system; glyphs they do
  not have come from the system's fonts as before. No library is added.
- **Icons and the logo are drawn by code** (`icons.cpp`, `brand.cpp`): outlines on a grid of 24 with one
  stroke width, sharp at any scale.
- **Motion** (`anim.hpp`): values that glide to their target by an ID (hover, the chosen row, the line under
  a tab, a filling bar), and windows that fade: popups, dialogs and panels in, popups out. 100–200 ms, fast at
  the start.
  - Frames are drawn only while something moves. `anim::running()` asks the main loop for the next one; the
    moment everything arrived the loop waits for events again, so an idle window costs nothing (spec 14.8).
  - Nothing waits for an animation: a click acts at once, the picture follows.
  - What is there when the program opens does not move. Settings → Appearance → "Smooth animations" turns all
    of it off.
- **The first row is the menus** File, View, Windows, Run, Help, then a small search button (Ctrl+K) and the run
  button. The name of the project and the switches of the panels are not repeated there.
- **Settings are rows**: a name, if needed one quiet line, the control at the right, in groups with a title. The
  AI has three pages (connections, who works where, MCP) and one dialog for a single AI.
- **Tools are icons**, what they do is in the tooltip, also while they are disabled. Words stay on decisions
  (Approve, Reject, Save), on the next step of an answer in the chat, in the settings and dialogs, and where the
  text is a value (a ticket, a block). Two tools side by side never share a look: Sketch is a pencil, Arrange a grid.
- **While a project is read** the cube of the logo turns in the middle of the window: a quarter of a turn in
  0.7 s, half a second of rest, the next quarter the same way. At each rest it is the frame of the logo. Without
  animations a word stands there; an error is always in words.
- **A panel lies over the others only when the human chose it.** One dropped beside every place goes back to its
  own. The side bar, the inspector and the chat take the whole height, the bottom panels stand between them.
  Layouts saved before version 2 give way once to this one.
- **An empty project is its chat**, with two other ways to start: add a block, draw a prototype.
- **The selection** (Ctrl+Shift+click) has the accent color and a light fill, unlike the yellow of blocks kept lit.
  What is not selected steps back but stays readable, since the selection lasts while the human works (ADR 0072).
- **Only real data.** The pictures show percentages and counters Karkas does not measure. The window shows
  what the model knows (drift findings, tickets and their steps, results of tests) and leaves the rest out.

## Why not the colors of the pictures

The first version took the colors from the pictures and was tiring to look at. Measured (WCAG 2 contrast, APCA
Lc, lightness L and chroma C in OKLCH; the values of the other themes are from their published sources):

| Theme | canvas L | text on canvas | Lc | chroma of green / blue |
|---|---|---|---|---|
| from the pictures | 0.18 | 15.9 | -95 | 0.19 / 0.19 |
| before the redesign (grey) | 0.24 | 10.3 | -74 | 0.12 / 0.17 |
| GitHub Dark Dimmed | 0.27 | 10.3 | -79 | 0.14 / 0.15 |
| One Dark | 0.29 | 6.6 | -56 | 0.11 / 0.12 |
| Catppuccin Macchiato | 0.28 | 9.9 | -77 | 0.11 / 0.11 |
| Nord | 0.32 | 9.2 | -80 | 0.08 / 0.06 |
| **now** | **0.25** | **10.9** | **-79** | **0.11 / 0.12** |

- Light text on a nearly black screen spreads (halation), more so with astigmatism. The author of APCA tests a
  ceiling of Lc -90 to -85 for dark mode (github.com/Myndex/SAPC-APCA/discussions/111): a working value, not a
  standard.
- Google's Material guidance: dark grey surfaces instead of black, and desaturated accents, because saturated
  colors "visually vibrate" on dark ones (codelabs.developers.google.com/codelabs/design-material-darktheme).
- The research on eye strain itself is not settled: NN/g finds no significant difference in fatigue between
  light and dark, and light is read better by most (nngroup.com/articles/dark-mode). So a light theme remains
  worth having; it is not part of this decision.

Blocks get hues of equal lightness and chroma (OKLCH), so none stands out by its color alone. The limits are
tests (`tests/palette_test.cpp`).

## Consequences

- The binary grows by about 1.6 MB of fonts.
- Window fading edits the vertices ImGui made for the frame (`anim::windows()` between `ImGui::Render()` and
  drawing); it needs `imgui_internal.h` and is checked again when ImGui is updated.
- The screenshots of the manual are out of date until they are taken again.
