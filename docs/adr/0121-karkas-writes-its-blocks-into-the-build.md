# 0121 — Karkas writes its blocks into the project's CMakeLists.txt, and asks a build command what it compiles

Status: accepted, 2026-12-26 (widens decision 1 of ADR 0030, extends ADR 0027 and 0028; bugs.txt 43, 44)

## Context

Since bugs.txt 32 a block beside imported code that no target compiles is named: NOT IN THE PROGRAM. Two things were left open. A person still had to write it into `CMakeLists.txt`, since ADR 0030 adds a file only to a list that names another one of its folder, and a new block has a folder of
its own. And with `[project] build_command` nothing could be said, as Karkas did not know what that command compiles.

## Decision

1. **A block goes to the target that compiles its users.** `CMakeLists.txt` is read (`triage/cmake_lists`: variables, lists, globs, `foreach`, folders, every branch of an `if`), not run. The target is the one that has the block already, else those that compile a block which calls it or reads its data,
   without those that link another one of them; else the only program that is not for tests. More than one program and nobody who uses the block: nothing is written.
2. **What is written**: its `impl/` files with `target_sources`, the `api/` folders it needs with `target_include_directories`, right behind the target, and the same of the blocks it uses. Later ones stand beside them, in order. A file a glob takes already gets only its missing folder. A block
   with stubs, an entry block and a file with `main()` are left out.
3. **The text is read again before it is kept**: the target must have exactly what was written more than before, or the file stays as it is.
4. **When**: at the end of a block's ticket, where files were added before (ADR 0030), and at `karkas test <block>` or `kk_run_tests` with a block, also when the program does not build because the block is missing. There it is built again with it. A program that built before
   and does not with the block gets the old `CMakeLists.txt` back, and the answer has the errors (a function that still stands in its old place too, for instance). One that did not build before keeps the block, since the errors that come now are the block's own, unless a function is there twice. A check of the whole project, a build of an agent and `karkas check` write nothing.
5. **A build command is asked in the way of its program**, after it ran: `compile_commands.json` of its build tree (Karkas sets `CMAKE_EXPORT_COMPILE_COMMANDS` for it, Meson writes one by itself), `ninja -t compdb`, `make -n -W <every source>`, the arguments of a compiler or of a plain shell script,
   else the object files that are no older than their sources. A tree from before the last change of `CMakeLists.txt` is not believed.
6. **Asking changes nothing.** make carries out lines with `$(MAKE)` even when it only shows what it would do, so a makefile where such a line does more than call make is not asked.
7. **Imported code with a build command is built by it**, also when blocks of Karkas stand beside it and there is no `CMakeLists.txt`. Karkas made one for these blocks alone before, and the command was never run.
8. **What nobody can know is said**: NOT KNOWN whether the program has the block, with the setting that helps. Karkas does not take silence for a yes.

## Consequences

- Block by block errors (bugs.txt 34) work for a build command as well.
- Other build files (a Makefile, `meson.build`, a script) are named and left to people.
- A target only a macro makes, or a name only CMake knows, is not found: nothing is written then, and the note stays.
- The object files are the weakest witness: one with the name of a source elsewhere hides that the source is not compiled. It is asked last.
