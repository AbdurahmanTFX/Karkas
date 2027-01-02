# 0129: The language and the build of a project are chosen from lists

Date: 2027-01-01. Status: accepted. Widens ADR 0016, 0027, 0051 and 0082.

## Why

The user, of the page "Build, run and tests": "why is it only CMake? Why not lists for the language and the kind of build at the top, as in the library?
Everything should work for other builds and languages too." Karkas ran any command already, but the page spoke of CMake in every C++ project, one had to
know the commands by heart, and a C++ project with blocks of Karkas was checked with a generated CMakeLists.txt whatever command it had.

## Decision

1. **`kk/edit/builds.hpp`** knows the kinds of build of each language Karkas knows, the usual one first, with the commands to build, to run and to test:
   CMake, Meson, xmake, Bazel, SCons, Ninja and Autotools for C and C++, Gradle and Maven for Java and Kotlin, npm, pnpm, Yarn, Bun and Deno for
   JavaScript, and so on; Make and just for all of them.
2. **The files of a project say which one it has** (`pom.xml`, `yarn.lock`, `meson.build`). `karkas init` and a language that the code settles take it. A
   command is offered only for what is there: no `npm test` without that script, no `make test` without that target, `./gradlew` where it lies.
   **Make and just are guessed only where the code needs a build and the file clearly has one**: a Python project with a Makefile for its texts stays
   one of pytest. `make` alone runs the first rule, which may be `clean` or `deploy-site`: it is the command only where that rule is called all or build or is
   seen to compile, else `make build` or `make all`, else there is none. A rule that needs `upload` or calls `scp`, `git push` or `./deploy.sh` is never
   guessed, whatever it is called: a check runs often, and nobody was asked. As far as the text of the Makefile says it; one that it calls is not read. The test that `npm init` writes, which only fails, counts as none.
   A build nobody was asked about is taken only where its program and what it starts are installed (`ready_build`): a `uv.lock` without uv, or a
   package.json whose packages are not there, leaves the project with the usual tests of its language.
   **A new project waits for its build**: Java without a pom.xml would fail each check. Its commands are named in comments, and set at the first check that
   finds the file (`fit_build`). Python, JavaScript, Rust and Go have theirs at once, as they always had.
3. **The choice is written down**: `build <kind>` in project.ksl (it was always `cmake-ninja`), the commands in karkas.toml, where anybody may change them.
   `build own` are commands of no kind. How the program is started is the person's own matter with every kind: a run command that did not come from one stays.
4. **CMake is one kind among others.** Where `build` names another one Karkas writes no CMakeLists.txt, the check uses the commands, and the window
   shows no row of CMake.
   Beside C++ the build of another main language (`build pytest`) says nothing of the C++, which CMake goes on building.
   With a command of the person's own for the tests it is still CMake that builds.
   A build chosen before its file is there says so behind its commands (`# until there is a package.json`) and is fitted to the file once, when that can be
   read. By the note Karkas knows a command as its own: one without it is never changed by a check.
5. **Nothing the person wrote is lost by a click.** Their commands stay in karkas.toml as `# own (cpp): ...` while a kind stands in their place, one line for each
   they ever wrote, by the language it was for; "Own commands" brings the last ones of this language back and takes what came with the kind. Their `std` and
   `test` stay in project.ksl as `# of C++: ...` and return with C++. Every other line of both files stays as it stands. A choice is made whole or not at all:
   where karkas.toml names a command in a way that cannot be changed line by line, it is an error and both files are as before.
6. **Another language** writes `lang`, brings its build, and takes the lines and commands that were of the one before, edited ones too (`pytest -q -x`): they are
   kept as comments and come back with the language and "Own commands". Commands of no language (`./tools/test.sh`) stay. No
   file of the code is touched: the AI rewrites it, or the code is new.

## Consequences

- A C++ project with blocks of Karkas that is built by Meson needs a meson.build from its AI, its tests too; the page says when the file is not there.
- Nothing installs a build program. A command of one that is not there fails with the words of the shell.
- Which tests belong to one block is known for the test programs of ADR 0100; with the others all tests run.
- `tests/integration/apps/builds_test.cpp` builds, starts and tests a small program with Meson, Make, Cargo, Go, Node.js, npm and unittest, each where it is
  installed. The commands of the other kinds come from their manuals and were not run here; a wrong one is corrected in its field on the page.
