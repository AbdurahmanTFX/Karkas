# 0074 — Karkas is built and tested on Windows itself

Status: accepted (extends 0046)

## Context

The Windows version was only cross-compiled on Linux (ADR 0046). The user builds it on Windows now. Trying that build
with the tools of Windows (MSYS2 UCRT64: GCC 16, CMake, Ninja), run under wine, showed what a cross build hides:

- every test program failed to build: the command that lists its tests goes through `cmd.exe`, and the `|` in
  `FAIL_REGULAR_EXPRESSION "test cases: *0 *[|]"` was a pipe there;
- a test whose name has `—` or `→` was found under a mangled name and ran no case;
- git with its default `core.autocrlf` would write CRLF into fixtures and golden files;
- `pkg-config` was required although a build of pinned sources asks it for nothing;
- tests whose stand-in for a program is a shell script, or that name a Unix path, could not pass;
- two bugs of the program: the test command of a project got the ticket's tests by `export ...;`, which `cmd.exe` does
  not know, and the compile check lost every `\` of the paths in `compile_commands.json`.

## Decision

- Presets `windows-native` (debug, tests) and `package-windows-native` (release, target `packages`), offered on Windows
  only. The compiler is MinGW-w64 GCC of MSYS2 UCRT64, as in the cross build; MSVC is not supported.
- `.gitattributes`: text files have LF on every system.
- Names of test cases are plain ASCII: the list of the tests passes through the code page of the system on Windows.
  (A `;` was forbidden already.)
- Test programs get the manifest of the programs themselves (UTF-8 code page, long paths).
- `FAIL_REGULAR_EXPRESSION` also for the tests of the window: a test that ran no case is a failure everywhere.
- C++ module scanning is off: the project has no modules, and it was a second process for every source file.
- `KK_TEST_FILES` is passed in the environment of the test command; `\` escapes only a quote in `compile_commands.json`
  on Windows.
- Tests with a shell script for a stand-in stay on Linux only where the script is the point (the stand-ins for
  Claude Code); the others have words for `cmd.exe`.
- `karkas-gui --scale F` fixes the display's scale in a check, so a screenshot is the same on a screen with 150 %.

## Consequences

- Checked under wine with the tools of MSYS2, not on a real Windows: the numbers are in docs/progress.md.
- Tests that need more than the compiler say so by failing: the team and review tests need git, the benchmark needs
  python3 on PATH; the 100 ms budget of an unchanged index is not met by a debug build under wine.
