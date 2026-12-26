# 0104 — Blocks for the library of all: what a block has to say of itself

Status: accepted, 2026-12-25 (amends ADR 0096 and 0103)

## Context

The library lies inside the program: a new block comes with a new version, and only from Karkas. The user wants it online, with blocks of other people, checked before anybody takes them. Before there is a server there has to be
an answer to what such a block is. The blocks of today do not give it: the code of a cache says "put the type of your project here", nothing says who made a block, what it does beside computing, or what it leaves to others, and how
it is used stands in a comment.

The user's words: a block gives real guarantees, does its own work and nothing else, has no tails, may have modes, consists of other blocks where it needs them, is general, and has a description in Markdown that an AI can read.

## Decision

1. **The card of a node says more** (`node.ksl`, all of it optional for a folder of one's own):
   - `by ivan`: its author; the full name is `ivan/camera_2d`. Without the line a node is of Karkas.
   - `mode smooth comes near the player without jerks`, `mode_ru smooth …`: the ways it works, chosen while the program runs. A variant (ADR 0103) is another code, a mode is not.
   - `right files it remembers the last number`: what it does beside computing (`net`, `files`, `process`, `env`) and why. No line: it only computes.
   - `not draws nothing: …`: what it leaves to others. `right_ru` and `not_ru` say the same in Russian.
   - `link cpp SDL3 SDL3::SDL3`: the library from outside its code in C++ is linked with, the package and the targets as CMake names them. Only names: the line gets into the build of whoever takes the node.
   - `take sessions@2`: the oldest version of a node it works with.
2. **A description and an example belong to a node**: `about.md` (and `about.ru.md`) in its folder, `<variant>/example` a small program for each language. Neither gets into a project, and neither changes what was measured. An agent
   reads them by `kk_shop(about=…)`, a person by `karkas shop about camera_2d --lang cpp`.
3. **`shop.rules` says what a node lacks** (`karkas shop check <node>`), without a model:
   - the card is whole (`check_node`), names its author and what it does not do; at most 7 functions, 3 to 6 guarantees, a guarantee for every mode;
   - `about.md` has its parts (What it is for, How it works, Modes, Settings, Example, What it does not do), names every function and mode, and is at most 8000 bytes: a model pays for each of them;
   - every language has an example, and its tests were measured on the code as it is and notice four of five small wrong changes;
   - every file is text people can read: no line over 400 characters, nothing that looks like a key;
   - nothing asks to change the code before it works ("put the type of your project here");
   - what the code does beside computing has its `right` in the card, and the card asks for no more than the code uses. Running code from a text (`eval`, `pickle`, `dlopen`) is not allowed at all.
4. **A library from outside is linked by the build itself.** Until now `install` was a note and the rest was the work of whoever took the node. Laying the code writes `cmake/library.cmake`: for each block with a `link` it looks for the package, says
   which block needs it and what to install when it is not there, and links the target. The generated `CMakeLists.txt` reads the file when a block comes from the library, before `cmake/user.cmake`, so a person has the last word.
5. **`karkas shop verify` runs the example too**, after the tests and before the small wrong changes: one that does not build, fails or does not end in 60 s makes the node one not to believe. In C++ it is built with the project and links the
   node alone, so it also shows that a library from outside is really there.
6. **The search for rights is a hint, no proof.** It looks for words (`socket`, `fstream`, `child_process`) in the code without comments and strings, also in what an import names. Who wants to hide something can. It keeps honest
   authors honest and shows a reviewer where to look; the code runs in isolation and a person reads it before it is signed (stage 5 of the plan).
7. **The 27 blocks of before are not measured by these rules yet**: `check_node` asks of them what it did. They are brought up to the rules in the next stage, C++ ones as templates.
8. **`camera_2d` is the first block by the new rules** (C++, Python, JavaScript): the camera of a 2D game, `rigid`, `lag` or `smooth`, inside the borders of a level. General without a type of its own to fill in: in C++ `update` takes any
   point with `x` and `y`.

## Consequences

- A right belongs to the whole node, not to a variant: `cache` will ask for `files` because its code on SQLite does, also where the plain one is taken. Whether that is too coarse shows when the blocks of before are brought up to the rules.
- The example is not part of what was measured (`code=`): a changed example is run by the next `verify`, not demanded by a test.
- A block for the library of all is more work than one for oneself: that is the point of it. A folder of one's own ([shop] folders) asks for none of it.
- `right` is what the server, the window and the approval can show before anything is taken.
- A version in `take` is only compared: nobody solves versions, a node works with the newest one of the catalogue or says that it is too old.
