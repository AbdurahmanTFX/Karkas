# 0124: Code nobody has cut is a box

Date: 2026-12-31. Status: accepted.

## Why

`karkas import` cut all code it found before the first task: 177 cards for zstd and 10 errors, 1581 cards for a game engine whose own code is
0.8% of the lines, the rest being SDL, glm and glad. A change in zstd touches one block in the median (ADR 0095), so nearly all of that map is
made for nothing, and its errors are Karkas's errors, not those of the code.

## Decision

1. **A box.** A leaf whose card says `files ./` and `box open` holds all code no other card has. Nothing is checked inside. It needs no entry
   block and no guarantees: where the program starts lies somewhere in it.
2. **The code of others is a closed box** (`files libs/SDL/`, `box closed`): nobody cuts it.
3. `files` takes a folder only on a card with `box`. The loader lists what is inside at each load, so a file made, renamed or deleted
   later needs no new import. Not in a box: build trees, `.git` and other hidden folders, `node_modules`, `__pycache__`, virtual
   environments, folders and programs of tests, a folder with its own `project.ksl`, folders of blocks. No link is followed. Of two boxes the
   inner one has the file.
4. A closed box has the status `foreign`, and its files are not read: they are known by size and time.
5. A card over found files may say how its border is tested: `border "<command>"`, `border none "<why>"`, or `border wanted` while nobody has
   written a test. A border is asked for when a piece is cut out of a box, never of the box.
6. A block over single files (`files a.c a.h`, ADR 0009) is what it was; `karkas import --whole` makes a map of them. Projects imported
   before are not changed.
7. **`kk_cut` (`karkas cut`) takes out what a task needs**: files, folders or functions (a function stands for its file, a header brings its
   source). No file moves; the new card names them, the functions others call (`fn`), those it calls (`call`, `use`) and, as a note, what
   both sides have in their hands without a call: variables, the environment, files, functions handed over. Which definition a name means is
   told by the includes and imports; where nobody can tell, nothing is said. What is written through a pointer that is handed on is not seen,
   and only C, C++, Python and JavaScript say what a function writes.
8. A variable written on both sides is no border a test could hold: the file that owns it is taken along, up to three times, then the cut is
   refused with the names. The tests of the old code lie in no box; those that name a function of the piece are listed.
9. **The test of a border runs on the old and the new code.** `karkas done` lays the code of the snapshot this task began with into
   `<data folder>/karkas/old/<project>/`, puts the present `tests/border/<id>/` over it and runs the command of the card there and in the
   project. It fails there: the test says nothing about the change (`border`). It passes there and fails here: the piece behaves in another
   way (`behaviour`). No test yet: `border`. `border none "<why>"` is a note. Asked only of pieces whose code changed.
10. Another behaviour passes when a person says so: `karkas accept <block>` or the button in the window, for exactly this code and these tests.
    There is no tool of the MCP server for it and the instructions say who decides; an AI with a terminal could still call it, as it could
    `karkas approve`.
11. Changed code in the box itself holds nothing, the answer names the files.

## Consequences

- Loading a schema with a box walks its folders. Listing 10 000 files takes some 20 ms.
- Rules: E09 a folder without `box` or a box without a folder, E08 `box` on a group, W17 a second open box, W07 a folder that is not there.
