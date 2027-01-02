# 0120 — A block says which language it is in, and a page stays a page beside another language

Status: accepted, 2026-12-26 (extends ADR 0051 and 0086; from a user's report on a page whose pictures are made by Python, bugs.txt 36–42)

## Context

`lang javascript html css python` of `project.ksl` names the languages of the project, not which block is in which. A project of that kind (a game in a page, its sprites drawn by a script in Python) got starter files in JavaScript for its seven Python blocks. And because Python
was in the list, the project no longer counted as a page: the starter files of the others had `export`, while the guide asks for classic scripts where nothing builds, and a page opened from its file loads no module.

The same report named five more things that cost its author time: reading data through a parent (`note model: { shift }`) did not count as depending on whoever makes it, the tests of a group ran nothing, `Math.floor` and `.join` were taken for links to blocks of that name (D09), the answer to a proposal
repeated every card, and a card had room for three notes.

## Decision

1. **A card may have a line `lang <language>`**, a group as well: then it holds for the blocks inside. It stands behind `est`.
2. **Without it Karkas finds out, in this order**: the line of the nearest group; where a block of the library came from; the files it has; the first language of the project for the entry block; the language of the blocks it calls or uses, or that call it, since these run together. Reading data crosses
   languages, so it says nothing.
3. **Nothing is guessed.** A block nobody can tell the language of gets no starter file, and W16 names it, once for a group in which no block has one. W16 also names a language the project does not have.
4. **A page with another language behind it is still a page**, when JavaScript comes first among the languages with code and HTML is there: its starter files are classic scripts with one global each and `index.html` loads them. Once the entry block has a script with `import` or `export` something puts
   modules together, and the starter files are modules too. A server in Python with a page (`lang python javascript html`) is no page.
5. **Six notes** on a card instead of three; `@project` keeps three.
6. **Who reads the data of a block depends on it**, with or without a link: `kk_dependents`, the neighbours of `kk_view` and the tests that run after a change have it, marked `handed`.
7. **The tests of a group are those of the blocks inside it**, and the answer says of which blocks there are none.
8. **A call on an object means a block only where that object can be the block**; names of the language, functions made in the file and blocks of another family of languages do not count for D09.
9. **`kk_propose_change` answers with the names and sizes of the cards** it would write, and with those lines that are not in the proposal. `kk_changes` shows what changes, with two lines around it.

## Consequences

- A project in one language, and one in C++, are read as before.
- A project of several languages gets W16 until its cards or files say what is what: one line on the group is enough.
- The notes of `project.ksl` and the limits of all other lines are as they were.
