# 0079 — A project in `lang auto` settles on the language of its code

Status: accepted

## Context

`karkas init` in an empty folder without `--lang` writes `lang auto` (MLANG-01, MLANG-02): the architect is told to
pick the stack for the idea and to say it in its report. Nothing wrote the choice down, so the project stayed in
`auto` after its agents had written all its code. `core::project_languages` gives no language for `auto`, and every
step that depends on the language did nothing:

- the build of the agents (`build()`, `kk_run_tests`, `karkas test`) was "build ok" without compiling a file: nothing
  to build in a project without C++ and without a build command (ADR 0051);
- the tests never ran ("no tests: a project in auto runs its tests with [test] command in karkas.toml");
- `karkas run` and the green triangle of karkas-gui ran CMake on a folder without CMakeLists.txt: Karkas generates
  one only for C++.

A platformer designed this way had ten blocks marked implemented, and none of their C++ had been compiled. With
`lang cpp` its build showed the errors at once.

## Decision

- **The code settles the language.** When the blocks of a project in `lang auto` hold code, its languages, most
  files first (`code_languages`, as `karkas init` detects them in a folder with code), become `lang` of project.ksl
  (`code::settle_auto_lang`). The card gets what `karkas init --lang <them>` gives a new project: for C++
  `build cmake-ninja`, `std c++20` and `test doctest`, plus the rules of a new project when the card has none.
  `[project] lang` of karkas.toml follows. For another language, the usual commands of that language are written
  where karkas.toml sets none, the same ones `karkas init` writes: `cargo build`/`run`/`test` for Rust,
  `go build`/`run`/`test` for Go, `pytest` for Python, `node --test` for JavaScript. Deterministic: no model is
  asked, the files decide.
- **When.** Before every build of the project: the build and tests of the agents and of `karkas test`
  (`TestService::build_and_test`), and the build of "build and run" (`TestService::build_program`). The first
  build after the first code settles it. Then the generated CMake builds the entry block's program
  (`build/<project>`), and Run runs it with no `run_command`.
- **A project without C++ and without a build command has nothing to build** in "build and run" too: it was
  already so for the agents' build. Its program is named by `run_command`, as before.
- **The single program of the project's own build becomes the program to run.** A project with its own build
  (its CMakeLists.txt or `build_command`) names its program in `run_command`. When it does not, and the build
  folder holds exactly one program after the build, `karkas run` (and the green triangle) writes that program to
  karkas.toml as `run_command`, says so, and runs it. With more than one program the human still chooses from
  the list.

## Consequences

- A project that was left in `auto` settles at its next build. If its code was written without a real build, the
  build now fails with the compiler's errors and the blocks are marked as failing their build: what is wrong is
  shown, and a ticket can fix it.
- Changing the language later is an edit of `lang` in project.ksl, as before; once settled, a project is no longer
  in `auto` and is never rewritten.
