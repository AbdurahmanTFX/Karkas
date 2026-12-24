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
   go on. Appendix E of the spec named two limits; its text is changed.
2. **A run that was ended says "not finished", and that is neither passed nor failed.** The answer begins with `NOT FINISHED:` and why, names what had failed by then and
   says what to do about a test that waits. It is not recorded as the state of the tests. A ticket does not close on it: it ends with "not checked", its work in
   place. When the tests did not end before the ticket either, what fails after it counts as new.
3. **A step runs the tests of its block, all tests run once before the ticket closes.** The tests of some blocks run alone in the projects Karkas builds, as before,
   and now in projects with a test command of their own: by the labels of ctest that are ids of blocks, by files for pytest, unittest, `node --test` and
   `go test`. For any other command `[test] block_command` says how, with `{block}`, `{dir}` and `{files}`. Where none of it fits, all tests run and the answer
   says so.
4. **`karkas test` ends with 1 when the project's own test command failed**; it ended with 0. Stopped from outside, as the window does it, it takes its tests with it: they
   ran on without anybody.
5. **Another agent tries to break the repair of a bug before the ticket closes** (`tester_repair.txt`). It gets the bug, what the ticket changed in the blocks and what the author
   says of it. It reads the whole project and writes nothing but tests, in Karkas' own blocks never over one that was there. Its model is at least `medium` and at least that of
   the author; one the user pinned for the block stays. In the mode `mcp` this holds without a model in karkas.toml too: its client answers for every tier.
   - What it breaks goes back to the block in the same ticket, with the tests that show it. The next repair is made by a model one tier above the author's, and these tests are not
     its to change: when one asks for something wrong, it says so and the tester looks again. After the fourth break the ticket goes to the user as "fixed in part".
   - A look that comes to no end, writes no test, or tests that do not build, says nothing. There is a second one, a tier higher; its word counts without a test too, and tests
     that still do not build are taken away again.
   - It is shown the code of the changed blocks before anything else of the project, the files that changed first. A client of the mode `mcp` shows 50,000 characters of a turn and the
     middle goes (ADR 0085): on the source of Karkas itself the cards and file names of thirty blocks around had pushed out the very code that was to be tried. Where those would take
     more than a third of the room, a block around is one line now.
   - When nobody can try the repair (no model answers, the tests cannot run or do not end), the repair stays, the ticket stays open and says why. Its next run begins with this look,
     not with the search for the bug.
   - With the tester switched off the ticket closes as it did, and its result says "nobody but its author tried the repair". A feature gets no such look: its tests are
     written before its code.
6. **What is left of a bug is the same bug.** Every agent is told where one bug ends: the same symptom, or the same cause by another way, is the same bug. A worker that
   reports a bug as fixed and names a part of it left in its own block is asked once to repair that too. What it leaves all the same goes to the next session of the ticket, as a
   repair that broke does. In other blocks, and for a feature, ADR 0086 stands: what is left becomes a ticket. `kk_note_bug` whose text names the ticket of a bug goes back to that
   ticket; with `distinct`, for another symptom and another cause, it makes a new one.
7. **The client of the mode `mcp` may look for itself.** It was told to read, build and test nothing. Now it answers for what it reports: it reads, builds and tries what it needs for
   that, gives what is wrong or left back to the ticket (`kk_ticket_run` with a note), and does not call "fixed in part", "not checked" and "nobody but its author tried it" done.
   A repair of a few lines it may make itself; the guide has a part on how such a repair is tried. Where the client has subagents, the run of a tester does not go to the one that
   wrote what it tests: it would try its own work.
8. **The instructions of the server are shorter than 2,048 characters**, those of both modes, and a test keeps them so. Claude Code cut longer ones there before its version
   2.1.296, without a word (4,096 since). Those of the agents' mode had 2,602: what fell away was, among others, never to start a command that waits for its agents.
9. **Folders are called what the project calls them** (T-0019). The line `dirs` of project.ksl gives blocks/, api/, impl/, tests/ and mocks/ other names (ADR 0001). The prompts, the
   descriptions of the tools, the context of an agent, the refusals of its sandbox, what `karkas check`, `status` and `brief` say, the guides for an AI client and the comments of generated
   files said the usual names all the same. Now one function (`project::in_own_folders`) puts the names of the project into what is written for every project. In five places the
   usual names stood in the logic too: the boundary of a subtree that a member of a team gets (the interfaces were neither frozen nor handed over), the rule D08 (contract tests in a
   renamed folder did not count), the files a page may mean, the files a brief names, and what counts as written by Karkas itself when the work of a subagent is reviewed.

## Rejected

- A longer limit (say 30 minutes): it is wrong again for the next larger project, and until then a hung test costs all of it.
- To take the time a run needed last for its limit: the first run has none, a slower machine is a hung test, and a new test is one too.
- To record what a cut run had said until then: the blocks it did not reach would look as they did before, and nobody sees which.
- To let the author try its own repair harder, by its prompt alone. The author of the weaker repair did try it at random, and that generator finds nothing in 41,000 cases when it
  runs again; two operations it never makes break the repair in 21 of 34,000. Who did not think of a case while repairing does not think of it while testing.
- A look at every change, not only at repairs: one more session for each block of each feature, where the tests of the contract were written by another agent already.
- To close the ticket and note what broke as a new one: that is what happened here. The user reads "fixed", and the rest waits for somebody to look into the list.
- Variables for the folders in the templates (`{{api}}/`): each new sentence would have to remember them. The texts stay readable as they are, and a test reads every request the agents of a
  project with names of its own get.
- To shorten nothing and count on new clients: which version a user has, Karkas does not know, and a rule that was cut away is not missed by anybody.

## Consequences

- A test program of doctest prints nothing while its cases pass. In a generated project ten minutes are therefore the limit of one program, not of one case.
- A hung test is noticed after ten minutes, not after two.
- A ticket runs all tests twice at least: before its first agent and before it closes.
- Settings with the old two limits are read without an error, and have no effect.
- A ticket of a bug costs one session more, two when the first look says nothing, and one more for each repair that did not hold. Who does not want that switches the tester off
  (`[agents] tester = false`, or in the chat).
- A bug ticket can end open though its repair is in place: "nobody but its author tried it" is no longer the same as done.
- In a project with folder names of its own the hash of a subtree's boundary changes once, for it covers the interfaces now.
