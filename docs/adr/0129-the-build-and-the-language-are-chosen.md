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
   one of pytest. `make` alone runs the first rule, which may be `clean` or `run`: it is the command only where that rule builds, else `make build` or
   `make all`, else there is none. The test that `npm init` writes, which only fails, counts as none. What a new project would be tested with is set at
   once where that program is installed, else it is named in a comment.
3. **The choice is written down**: `build <kind>` in project.ksl (it was always `cmake-ninja`), the commands in karkas.toml, where anybody may change them.
   `build own` are commands of no kind. How the program is started is the person's own matter with every kind: a run command that did not come from one stays.
4. **CMake is one kind among others.** Where `build` names another one Karkas writes no CMakeLists.txt, the check uses the commands, and the window
   shows no row of CMake.
   Beside C++ the build of another main language (`build pytest`) says nothing of the C++, which CMake goes on building.
   A build chosen before its file is there is fitted to the file at the next check (`fit_build`): only commands Karkas wrote, only those the file has nothing for.
5. **Nothing the person wrote is lost by a click.** Their commands stay in karkas.toml as `# own: ...` while a kind stands in their place, and "Own commands" brings
   them back; their `std` and `test` stay in project.ksl as `# of C++: ...` and return with C++. Comments and line ends stay.
6. **Another language** writes `lang`, brings its build, and takes the lines and commands that were of the one before; the person's own commands stay. No
   file of the code is touched: the AI rewrites it, or the code is new.

## Consequences

- A C++ project with blocks of Karkas that is built by Meson needs a meson.build from its AI, its tests too; the page says when the file is not there.
- Nothing installs a build program. A command of one that is not there fails with the words of the shell.
- Which tests belong to one block is known for the test programs of ADR 0100; with the others all tests run.
- `tests/integration/apps/builds_test.cpp` builds, starts and tests a small program with Meson, Make, Cargo, Go, Node.js, npm and unittest, each where it is
  installed. The commands of the other kinds come from their manuals and were not run here; a wrong one is corrected in its field on the page.
