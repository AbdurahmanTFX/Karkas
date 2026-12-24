# 0100 — Checks run to their end, and a repair is tried by another

Status: accepted, 2026-12-24 (amends ADR 0028, 0029, 0085, 0092, 0093)

## Context

One error of Karkas (the window ended while a panel was widened) was repaired twice by the same model: once with the help of Karkas 0.4.0, once
without it. The repair made with Karkas was the weaker one: it still ended the window in cases the other one survives. Both sessions knew the cause
after five minutes. The difference was how hard the repair was tried, and there Karkas did not help, it stood in the way:

- The tests of the project take 190 seconds. Karkas ended them after 120, six times out of six. What such a run did not say was taken for "failed before
  the ticket", and the ticket closed.
- Each step ran all tests of the project, where those of one block take seconds. Nobody tries much at that price.
- The testers have no part in a bug: nobody but its author looks at a repair.
- What was left of the same error was noted as an error of its own, and the ticket closed as fixed.
- The instructions of the mode `mcp` forbade the client to read, build or test anything itself; the instructions of the project asked for it.
- Agents were told to look into `impl/` in a project whose code lies in `src/`.

The user asked for all six to be repaired and said about the first: Karkas is to see whether everything is in order, and no more than that.

## Decision

1. **Builds and tests take as long as they need.** There is no limit for the whole run any more; `[limits] build_timeout_s` and `test_timeout_s` are not read.
   A run is ended in three cases: it has written nothing for ten minutes (`[limits] silence_s = 600`, 0 = never), the user stops it, or it has written more than
   256 MB, which no build does that ends by itself. A test program of a generated CMake project that hangs is ended alone and named as a failure, the others
   go on. This is another rule than section 19 of the spec, which named two limits; its text is changed.
2. **A run that was ended says "not finished", and that is neither passed nor failed.** The answer begins with `NOT FINISHED:` and why, names what had failed by then and
   says what to do about a test that waits. It is not recorded as the state of the tests. A ticket does not close on it: it ends with "not checked", its work in
   place. When the tests did not end before the ticket either, what fails after it counts as new.
3. **A step runs the tests of its block, all tests run once before the ticket closes.** The tests of some blocks run alone in the projects Karkas builds, as before,
   and now in projects with a test command of their own: by the labels of ctest that are ids of blocks, by files for pytest, unittest, `node --test` and
   `go test`. For any other command `[test] block_command` says how, with `{block}`, `{dir}` and `{files}`. Where none of it fits, all tests run and the answer
   says so.
4. **`karkas test` ends with 1 when the project's own test command failed**; it ended with 0. Stopped from outside, as the window does it, it takes its tests with it: they
   ran on without anybody.

## Rejected

- A longer limit (say 30 minutes): it is wrong again for the next larger project, and until then a hung test costs all of it.
- To take the time a run needed last for its limit: the first run has none, a slower machine is a hung test, and a new test is one too.
- To record what a cut run had said until then: the blocks it did not reach would look as they did before, and nobody sees which.

## Consequences

- A test program of doctest prints nothing while its cases pass. In a generated project ten minutes are therefore the limit of one program, not of one case.
- A hung test is noticed after ten minutes, not after two.
- A ticket runs all tests twice at least: before its first agent and before it closes.
- Settings with the old two limits are read without an error, and have no effect.
