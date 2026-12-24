# 0008 — GUI settings, interface language and block sizes

Status: accepted

Section 14 does not mention an interface language, and 14.2 says the node size is
computed in advance from the text width. Added on request:

- Interface language: English and Russian (apps/gui/i18n.cpp, keys are the English texts).
  Window and popup titles use "Text###StableId", so the docking layout does not depend on
  the language. Schema data (ids, purposes, KSL) is shown as written. A test checks that
  every `tr("…")`/`title("…")` text of the GUI sources has a Russian translation.
- User settings live outside the project, in `$XDG_CONFIG_HOME/karkas/gui.json`
  (default `~/.config/karkas/gui.json`): `language`, `block_scale`, `ui_scale`. The default
  language comes from LC_ALL / LC_MESSAGES / LANG. They are personal preferences, so they do
  not go to karkas.toml (which is in git and shared by the team). Headless runs
  (`--frames`) never write the file.
- Block sizes: the size from 14.2 is still the default, multiplied by `block_scale`
  (0.6–2.5). A block can be resized by its bottom-right corner; the size is saved next to the
  manual position in `.karkas/layout/<view>.json` as `[x, y, w, h]` (old `[x, y]` entries are
  still read; "size 0" = automatic). The layout engine gets the actual sizes, so automatic
  layout never overlaps blocks.
- Limits: a block is never smaller than 120 × 56 canvas units (and never larger than
  1600 × 1200), so it cannot shrink to a dot.
- Text follows the size: font scale = min(width / default width, height / default height),
  clamped to 0.55–2.5; line spacing scales with it; lines that do not fit end with "…";
  ports that do not fit fold into "+N" pins (links to hidden ports attach there).
- The text of the schema has one size at zoom 1 (2026-12-24, T-0001): 15 px, whatever `ui_scale` and the scale of the
  display ask for. It was the text of the window before: at 150 % the blocks grew and their saved places did not, so they
  lay on each other. Places, sizes set by hand, bends and sketches are in units of that one text now. A larger text of the
  window shows the schema at a larger zoom: "Fit to view" zooms in to 1.5 times the text size at most, and a new
  `ui_scale` zooms the open schema around its middle. Menus and tips over the schema have the text of the window.
  Not chosen: to convert the saved places by the text size when they are read and written; the files do not say at which
  size they were saved. So a level arranged by hand at another text size or on a display of another scale lies farther
  apart (below 100 %: closer) than it did, once. `block_scale` changes the sizes and not the places, as before.
