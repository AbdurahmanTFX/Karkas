# 0116 — No ready block comes with the program, the library brings them

Status: accepted, 2026-12-26 (C-0103; changes ADR 0096, 0105 and 0110)

## Context

The blocks of the library were built into the program, and the internet only brought newer ones. So there were two libraries: one that everybody had, and one behind the sign-in. The user wants one: the library opens after the sign-in, and the program
holds no blocks.

## Decision

1. **The program knows the words and the types, no block.** `templates/shop/words.ksl` and `types.ksl` are embedded: formulas and links are read with them, also those of blocks of one's own. `shop::dictionary()` stands where `built_in()` was.
2. **What a project can take lies on the computer**: the blocks from the internet, one's own, and those of `[shop] folders`. Nothing else changed for them: they are signed, work without the internet, and go into a project as a change to be approved.
3. **The window brings them by itself, once**: at the first look into the library after the sign-in, when no block from there lies on the computer. When that fails, the reason stands there and the arrows try again. This is the one case beside point 7 of
   ADR 0105 in which the window goes to the library without a press of that button; the sign-in is the word for it.
4. **Without blocks everybody says so**: `karkas shop` and the tool of the MCP server answer that `karkas shop update` brings them. Agents that look for ready blocks find none and write the code themselves, as before the library.
5. **`templates/shop` stays the place where the blocks of Karkas are written, measured and published from**: `karkas shop --folder templates/shop ...`. `publish` and `release` need that option now, as the program has no blocks to give.
6. **The tests use the blocks of this repository** as a library that lies on the computer (`KARKAS_LIBRARY`, `tests/support`), so they need no internet and check what would be published.

## Consequences

- A computer that never was in the internet has no ready blocks. A folder of blocks can be brought to it by hand: `[shop] folders`, or the folder of `KARKAS_LIBRARY`.
- What was not published is in no program: a new block or version reaches people only through the moderator.
- A project that took blocks before keeps them: their code is its own.
- When the library is away for long, nobody new can use it. The program and the projects go on.
