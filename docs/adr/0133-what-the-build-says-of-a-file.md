# 0133: What the project's own build says of a file goes before guessing

Date: 2027-01-02. Status: accepted. Extends ADR 0028 (`compile_commands.json` for the check of single files) and T-0039 (the language of a file by its name). New block
`analysis.commands` (C-0154).

## Why

Karkas reads C and C++ without a compiler. Three things it could only guess:

- **The language of a header.** `.h` says nothing; whether `new` or `class` in it is a name was guessed from its text.
- **Which file an `#include` means.** Every file whose path ends like it was possible. With two files named `conf.h` a link of the schema came from whichever block was linked already, or from none.
- **What a macro stands for**, where the parser loses its way at it.

The build knows all three, and CMake, Meson, Ninja and Bear write it down in `compile_commands.json`.

## Decision

1. **Where it is looked for** is as before: `[project] compile_commands`, the root, the build folder (`[project] build_dir`, `build` by default) and the folders right under it. Nothing is built or
   configured for it. The reader moved from `build.testing` to `analysis.commands`, so that both the analysis and the check of single files use one.
2. **The language**: first what the command says (`-x`, `/TP`, a C++ compiler, the name the compiler goes by), then the name of the file, then its text. A header has no command of its own: it is of
   the language of the files that include it, directly or through others. Where C and C++ files both include it, it stays with its name and its text, as now.
3. **An include** is looked for as the compiler does it: beside the file (for `"..."`), then `-iquote`, `-I`, `-isystem`, `-idirafter`. Found in a folder outside of the project first, it is not the file
   of the project with that name. Found nowhere, it is read as now. A file compiled in several ways has the files of all of them.
4. **Macros help and never hide.** All branches of every `#if` are read as before, also those a `-D` would switch off, and headers behind them count. A macro of the command is written out only where the
   text read without it gives fewer definitions and the text read with it has all of them and more. So the hash of a definition does not depend on the command. `#include CONF_H` with
   `-DCONF_H="conf.h"` is that include. Only macros with an empty value, brackets or the name of a file are used: a number changes nothing that is read.
5. **Without the file, with a broken one or an old one nothing fails.** An entry that says no file or no command, or names a file that is not in the project, is left out. A file the list does not name is
   read as now, unless one it names includes it.
6. The index reads a file again when what the build says of its language or its macros changed, and only then.

## Consequences

- **Two machines may differ**, one with a build and one without. `karkas check` then differs only in what was a guess: an include that several files of the project could mean, and the language of a
  header whose text tells nothing. Who wants the same answer everywhere, in CI too, configures the project before the check, or keeps the file at a fixed place and names it with
  `[project] compile_commands`.
- A project Karkas builds itself keeps its build in `.karkas/build`. It is not looked at: there the schema says which folders a block sees, and the answer of `karkas check` must not depend on whether
  somebody has built already.
- A generated header is found only when it was generated. Before that the include is read as now.
- An old list names folders that moved. Then an include is not found by it, and it is read as now. A list that finds another file than the present build does is believed until the build is configured again.

## Not done

- Nothing asks a compiler, and `#if` is not evaluated. What clangd or another language server could add is a question of its own.
