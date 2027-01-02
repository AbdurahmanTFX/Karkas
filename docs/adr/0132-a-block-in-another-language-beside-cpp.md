# 0132: Beside C and C++ a block in another language is one of its own

Date: 2027-01-02. Status: accepted. Extends ADR 0051, 0086 and 0120 (ticket T-0022).

## Why

`lang cpp python` of `project.ksl` was allowed, and the card of a block could say `lang python`. Nothing came of it: every block of a project with C++ had to have
`api/` and `impl/`, W16 said that the line changes nothing, and its tests ran nowhere. The tests of a project that Karkas builds are those ctest finds, and ctest knows
what CMake built. `kk_run_tests` of a Python block said "ok" without having run one of them, and `[test] command` of karkas.toml was not read there either.

## Decision

1. **The card says it.** In a project with C or C++ a block is C++ unless its card, the nearest group around it, or the place it came from (`origin shop:... lang=`)
   says another language. Files and links are not asked as in ADR 0120: a script beside C++ code is most often something the code or its tests read.
2. **Such a block lies as outside C++**: its files right in its folder, its tests in `tests/unit/`, no header and nothing to freeze. Who looks at a block asks for
   the block (`project::flat_block`), who looks at the project asks for the project (`flat_blocks`).
3. **Its tests run with those of C++**, in `karkas test`, `kk_run_tests` and the check of the whole project: by `[test] command` where it is for that language, else by the
   usual command of the language (pytest or unittest, node). Each block has its numbers. Asked about such blocks alone, nothing is built.
4. **Who cannot be tested is named**: `NOT TESTED: lexer. Nobody knows how their tests run`, and the work does not count as tested.
5. W16 names only a language that the project does not have.

## Consequences

- A project with the line `lang` on a card beside C++ was told that it changes nothing. Now it does: the block needs no `api/`. Code of it that lies in `impl/` is still
  its code.
- A test in C++ that reads a Python file of its own block is as before: the block has C++ code, and its Python files are not run.
- C++ that calls a block in another language is a link of the schema. How they talk (a process, a file, a library) is for the people of the project to say.
