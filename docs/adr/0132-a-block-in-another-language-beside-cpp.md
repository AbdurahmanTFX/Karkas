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
4. **Who cannot be tested is named**: `NOT TESTED: lexer. Nobody knows how their tests run`, and the work does not count as tested. A block whose tests are all skipped is
   named too: it has neither passed nor failed.
5. W16 names only a language that the project does not have.

## Consequences

- A project with the line `lang` on a card beside C++ was told that it changes nothing. Now it does: the block needs no `api/`. Code of it that lies in `impl/` is still
  its code.
- A test in C++ that reads a Python file of its own block is as before: the block has C++ code, and its Python files are not run. With `lang python` on the card
  they are: the card says whose tests they are.
- C++ that calls a block in another language is a link of the schema. How they talk (a process, a file, a library) is for the people of the project to say.

## After a second reader (2027-01-02)

- A block counts as one without C++ only when it has no file in C or C++ at all. A script beside a test in C++, or beside starter files, had been enough: such a block
  was no longer built, its failing test in C++ said "none found". That hit projects in C++ alone too.
- Tests of a block in two languages give one answer. There were two, and the later one was kept: a block with a failing test stood as passing.
- The numbers are read from the line the runner ends with, as a whole line. A test that printed "40 passed" had its block called passing. A run that failed never counts
  as many passed as there are tests. Karkas' own runner of Python tests always says its sum: where it is missing, a test ended the program, and that is a failure.
- `ctest` stays ctest in any dress (`ctest; echo done`, `timeout 50 ctest | cat`): these blocks are tested by the usual command of their language.
- A group of such blocks is asked about like the blocks themselves: no C++ is built for it, and a fault elsewhere does not keep its tests from running.
- The entry block may be one of them: `karkas run` starts its file.
- **Once more, after the repairs above.** The sum of Karkas' own runner begins on a line of its own: a program started by a test that leaves its last line open had its block
  called failing. One skipped `subTest` no longer makes the whole test a skipped one. A header among the data or the mocks of the tests is nothing CMake has a target for, so it does
  not tie a Python block to the C++ build.
- `only_ctest` reads the command as a shell does, with quotes, brackets, `if`, `sh -c "..."` and where the output goes: `ctest 2>&1 | tail -5` and `ctest -E 'a|b'` passed for every block.
  `sh tests.sh ctest` is the project's own script.
- **`karkas done` holds a changed block none of whose tests ran** (`TestRun::not_tested`), skipped or of a language nobody can test here. It had said DONE: the names stood in the text alone.
- Karkas' own runner calls what pytest and unittest call around a test (`setUpClass`, `setup_module`, `setup_function`), finds test classes inside test classes, and says of an async
  test that it was not run. Before, it passed without a line of it having run. In a project in Python alone a test that ends the program fails as well.
- **And a third time.** `ctest -j$(nproc)`, `ctest; date` and `bash -lc "ctest"` were not known as ctest, so a failing Python test passed. A list of programs that run no tests is never complete:
  now a command is ctest's when it calls ctest and nothing beside it says by its name that it runs tests (`pytest`, `run_tests.sh`, `npm run test:py`, the target `python_tests`). Wrongly taken for
  ctest, the tests of other languages run twice; missed, they pass without having run. Over 100 commands of both kinds are in `commands_test.cpp`.
- A project in Python alone whose tests are all skipped was DONE: `NOTHING WAS TESTED` is said there too.
- Karkas' own runner makes a class and a module ready once for all their tests, not once for each: tests that share what `setUpClass` made failed. `__test__ = False` and a lone `runTest` are known.
- Left open (T-0047): `go test` with every test skipped, `node --test-reporter=dot` and a silent pytest still count as passed, and `python3 -X utf8 -m pytest` is not known as pytest.
