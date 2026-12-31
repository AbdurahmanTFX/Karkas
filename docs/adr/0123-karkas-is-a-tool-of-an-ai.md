# 0123. Karkas is a tool of the user's AI, not an AI

Date: 2026-12-31. Status: accepted.

## Context

The specification has agents of its own: architect, testers, workers, composer (sections 11 to 13), and mode mcp (ADR 0024, 0055) lets a
client answer their turns. Two projects in one week showed what this costs. for-birthday (2026-12-26/27): a working game was handed from
agent to agent, its scenes came back as stubs, every ticket ended with a question to the user, and at the end of it the program did not start
although every step was reported as done. The same model in an ordinary chat had made the game.

What helped there was never the agents. It was the schema a person can read, the checks a program makes, and being able to go back.

## Decision

- `[agents] mode = "tool"`: the AI of the user works in its own chat and Karkas is its tool. A new project of code gets it, with
  `auto_approve = true`. A project that has a karkas.toml keeps its mode, and a file without the line means "api" as before. `karkas mode`
  switches.
- In this mode the MCP server offers nothing that starts an agent or serves one, and `karkas task`, `implement`, `design` and the like say so
  and name both ways on. The agents stay in the program for the modes "api" and "mcp"; they are deleted when two projects were made well
  without them.
- A change of the schema that passes its check is applied at once, since a snapshot is there to go back to (ADR 0122). It waits for a person
  when `auto_approve` is off, and when the project has imported code and the change takes away or alters a function another block calls:
  who else uses such code no card knows.
- "Done" is said by the program. `karkas done` (`kk_done`) builds, runs the tests, starts the program for a moment and looks at its window,
  and compares with the snapshot: a call that is on a card and not made any more, a function that is declared and written nowhere, a block
  without code, a test that checks nothing or that no build takes. What was there before the task is a note and keeps nobody.
- The hooks of the client (`karkas ai connect claude`) take the snapshot when a message comes, and at the end of a turn that changed the
  program and was not checked they send the AI back, twice at most. Then the user is told what is missing. It may stop with a question it
  has noted: `kk_done(ask)`. A turn that only answered is never held.

## What had to change for it

- D13: a function that the api/ of a block declares and no file defines. The header was there, the body never came, and nothing said so.
- D10 reads the comments of the file's own language: "total() comes later" is not a call.
- A test file no build takes and a test without a single check are named (`TestRun::tests_left_out`, part `idle` of build.testing).
- The look at a window needs stb_image, until now a dependency of the window alone (ADR 0021): it is in every build now. It is one header and brings no
  library.
- The program is looked at six times within `[done] wait_s`, on a screen of its own (Xvfb) where there is one. Without a screen, and for a
  program that needs one, this is a note and not a failure.

## Consequences

- Without a client that has hooks (Cursor, Codex) only the instructions ask for `kk_done`: nothing holds there.
- The check costs a build and the tests at the end of a task. The hook itself builds nothing: it reads the last answer and whether files were
  changed since.
- Sections 11 to 13 of the specification describe the modes "api" and "mcp" only.
