# Building Karkas from source

[Русская версия](building.ru.md) · [Back to the start](../README.md)

GCC 14+ or Clang 18+, CMake 3.29+, Ninja, SQLite 3 with FTS5, libcurl and OpenGL; if you like, ccache, mold and Graphviz. The other
libraries come from the system or are fetched at pinned versions.

```sh
cmake --preset dev && cmake --build --preset dev     # debug build with tests
ctest --preset dev                                   # 1969 tests
cmake --workflow --preset package-linux              # packages in build/package-linux/packages
cmake --workflow --preset package-windows            # the same for Windows (MinGW-w64)
```

Arch Linux: `sudo pacman -S cmake ninja gcc sqlite curl glfw`, and `mingw-w64-gcc wine` for the Windows build.

On Windows itself: Git for Windows and [MSYS2](https://www.msys2.org) with
`pacman -S --needed mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,python}`. Then in a command prompt:

```bat
set PATH=C:\msys64\ucrt64\bin;%PATH%
cmake --preset windows-native && cmake --build --preset windows-native
ctest --preset windows-native
cmake --preset package-windows-native && cmake --build --preset package-windows-native
```

MSVC is not supported ([ADR 0074](adr/0074-building-on-windows.md)).

## What lies where

Karkas is itself a project of Karkas: the folders of `src` are its blocks, each with a card, and `karkas check` compares them with the code.

```text
src/base        text, errors, files, processes, graphs, Markdown, embedded texts
src/project     a project as data: KSL, the schema, karkas.toml, tickets and the other records
src/analysis    what the code and the cards say: facts, the index, views, drift, layout
src/guarantees  what each part of a block guarantees: comparing, searching, assembling formulas
src/edit        changes made without a model: cards, interfaces, generation, import, notes, team
src/build       the target project built and tested, its failures read
src/shop        the library of ready blocks: finding one, taking it into a project, checking it
src/models      the AIs: APIs, command-line clients, cost, connection
src/agents      roles, tools, the engine from an idea to a closed ticket
src/apps        karkas (the command line), the MCP server, karkas-gui (the window)
tests/          integration tests, helpers, fixtures, golden files
templates/      prompts, templates of target projects, the ready blocks (published from here, not in the program)
packaging/      icon, menu entry, install scripts, Windows resources
docs/           SPEC.txt (the specification, in Russian), adr/ (decisions), progress.md
```
