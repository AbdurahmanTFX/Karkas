# 0125: What a ready block needs, gives back and breaks is said

Date: 2027-01-01. Status: accepted.

## Why

A block of the library was measured by its tests alone. That it imports a library its card does not name, that this library asks for the
source of the whole program, what lies inside of an answer, whether a new version breaks the blocks that work with it: all that was found by
whoever took it. The site and the window showed "needs argon2-cffi" without a version.

## Decision

1. **A hidden dependency is a refusal.** `check_node` reads the imports of the code, the tests and the example of each variant. What is
   not of the language or its system, not of the block, no block it takes and on no line of its card is named with file and line. Python,
   JavaScript, TypeScript and C++; of other languages nothing is said. An import in `try` or inside a function counts, one in a text does not.
2. **The passport of a library** is the line `install`, longer than before:
   `install <variant> <name> <version> <licence> [import=<module>] [from=<address>]`. One version, no range: everybody gets what was tested.
   No new word `lib`: Karkas 0.5.0 refuses a node with a line it does not know, and shows anything after `install <variant>` as it stands. What only
   runs the code (`Node 22.13+`, `Python 3.12+`) stays a plain line. Each variant has lines of its own.
3. **Licences.** GPL, AGPL, EUPL and the like ask that the program is given away too, LGPL, MPL, EPL that changes of the library are. Code
   with such a library is offered to nobody who has not named it, neither by a search nor to an AI that designs; whoever takes it by name is told. `MIT OR
   GPL-2.0-only` is free, `MIT AND GPL-2.0-only` is not. A licence nobody here knows is refused in the library and told in a block of one's own.
4. **A finished project of the internet** comes the same way: `from=https://github.com/<owner>/<repo>` and a thin layer in the block. Its
   code is not copied into the library.
5. **What a function gives back is said.** An answer that is no plain value (`text`, `bool`, `int`, `bytes`, `seconds` and lists of them) and no common
   type needs a note by its name or by that of the function: `note answer: { token, wait }`. Without one `check_node` refuses. 13 blocks got
   their line, read from their code in three languages. `pack` takes such notes along; every other note of a card belongs to the project
   and stays there.

## Consequences

- `take` says what to install and installs nothing.
- The lists of modules that come with a language are in `own_modules.cpp` and grow by hand: Python 3.14, Node 24, C++23.
