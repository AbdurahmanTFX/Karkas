# 0078 — Design mode: the tools of the schema draw on the sketch

Status: accepted (changes 0035)

## Context

The prototype of ADR 0035 ("Sketch", a toggle of the toolbar) added ghost blocks and dependencies with tools of its
own (a "+" in its bar, "Add a prototype block here" in the menu of the canvas). Every other tool kept editing the real
schema while the sketch was on: the "+" of the toolbar opened the dialog of a real block, the menu had both "Add a
prototype block here" and "Add block...", a link dragged between real blocks proposed a real link, Delete proposed to
remove a real block, Undo took back an edit of the schema. The human asked for a *mode*: the same buttons as always,
all of them working on the design.

## Decision

- The toggle is called **Design mode**. While it is on (and not in a notes workspace):
  - "+" of the toolbar, the command Add and "Add block..." of the canvas menu add a block of the sketch (at the middle
    of the view, or where the menu was opened). The sketch's own "+" and the separate menu item are gone.
  - Any dragged link is a dependency of the sketch, also between two real blocks; its direction follows the kinds of
    the two points (a function is called, an in point receives), whichever was dragged first.
  - Delete removes blocks of the sketch (with their dependencies); a real block or line stays, and the bar says that
    the mode changes only the sketch.
  - Undo (the button, the key, the palette) takes back the last change of the sketch: up to 100 states are kept.
  - In the menu of a real block, Add port, Rename, Split and Merge are disabled and Remove is replaced by the hint.
    Looking (open the card, the folder), pinning an instruction and the size of the block stay.
- An empty sketch follows the level shown, so the mode draws where the human is; a sketch with blocks stays on its
  level, and "+" opens that level first.
- The inspector's editing of a card's text is not part of the canvas and stays as it is.
- A block of the sketch has **functions and ports**, as a block of the schema has: the block dialog lists them as
  lines of a card (a direction fn / in / out and the rest: `update(dt: float) -> void`, `frames Frame[]`), and the menu
  of a sketch block has "Add function or port...". They are drawn as rows under the purpose (functions and inputs on
  the left, outputs on the right) with points of their own: a link dragged to one keeps it (`from_port` / `to_port` of
  the dependency, e.g. `fn load`), and the line ends at its row. In `.karkas/prototype.json` a block has `ports:
  [{dir, name, type}]`; kk_prototype takes the same. The architect reads them under their block (`  fn    load()`) and
  keeps each one on the block or a block inside it, or names it in its deviations: the program checks it like the
  blocks and dependencies (`fn saver.load is not kept`). A sketch sent before gives the agents the functions its
  blocks still lack.
- A new block of the sketch goes near the middle of the view where it covers no other block (`free_spot`); it went on
  top of (and under) a block of the schema before.
- "Add block..." of the canvas menu in the mode crashed karkas-gui (an assertion of ImGui): it asked the popup for the
  place it was opened at after the item had closed it. The place is now kept when the menu opens. The old
  "Add a prototype block here" item had the same fault.

## Consequences

- No separate prototype tools to learn: the mode decides where the tools draw.
- Dependencies between real blocks drawn in the mode go to the architect with the sketch instead of becoming links
  at once; to link two real blocks now, leave the mode.
