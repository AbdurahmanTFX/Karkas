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
- What one message left undone is still the work at the next, until a check passed: without that "go on" made every stub something that was there
  before. It is measured from the first message since which work is open.
- With two chats at work each answers for itself. What a chat did is read from the file its client writes it down in (`transcript_path`): the files
  it wrote, and whether it ran a command that may have written others. Without such a file a chat answers for every change.
- A ticket opened during the work excuses a failing test only of a block the work did not touch.

## What had to change for it

- D13: a function that the api/ of a block declares and no file defines. The header was there, the body never came, and nothing said so.
- D10 reads the comments of the file's own language: "total() comes later" is not a call.
- Imported blocks are free of D10, their cards were read from the code. The gate compares them with the snapshot: a call that was made before the
  task and is not any more is a stub like any other. In a copy of that game the emptied fishing scene is named by it, the emptied first
  screen by the empty window.
- A project with a build of its own names no program to start. When its build folder holds one, the gate starts that one.
- A test file no build takes and a test without a single check are named (`TestRun::tests_left_out`, part `idle` of build.testing).
- The look at a window needs stb_image, until now a dependency of the window alone (ADR 0021): it is in every build now. It is one header and brings no
  library.
- The language an idea names ("habit tracker in python") is the language of the project, not `lang auto`; a word that means something else too
  ("go", "rust") counts after "in", "на" or beside another language. A change may carry `lang <languages>` for a project in `lang auto` without
  code: its approval writes them with the usual commands of that language. Before, the first change of every new project went without them.
- A block of the library names nobody in its code, it is handed what it works with. So the schema showed `login` alone, and "who depends on
  sessions" said nobody. The line `origin` of its card says it now: `origin shop:login@2 takes=passwords,sessions,rate_limiter`, by the names they
  have in this project. The views show it as `handed`, the window as a thin line. It is no `call`, so nothing asks the code for one.
- D02 for an entry block: what it uses and its card does not say is a warning, once for each block. An entry was free of it, and an AI that wired
  a new block there left the schema behind. In C++, where the composition root makes every leaf (5.7), only a leaf without any link is named.
- A change that came from `take --folder F` carries `folder <F>`: the approval finds the code there. Without it a skeleton was laid. A folder that is
  gone refuses the approval before a card is written.
- What waits already is not proposed a second time.
- W04 of the specification warned of " and " in a purpose. "keeps the habits and the days" is one thing; people answered it by writing worse
  sentences. Only the length counts now.
- Outside C and C++ a program that dies ends with an ordinary exit code. What it wrote tells: "Traceback", "panicked at", "panic:" and the like. One
  that asks for something and finds nobody to answer is not called broken.
- Which failed tests are known is asked by block, so a runner that names a test without the way to its file (unittest, go, cargo) is read too.
- The program is looked at six times within `[done] wait_s`, on a screen of its own (Xvfb) where there is one. Without a screen, and for a
  program that needs one, this is a note and not a failure.

## The window

- The panel "Task" stands where the chat was: which AI is connected or a button that connects one, the blocks changed since the last message
  to it, the last answer to "is it done?" with a button that asks again, the changes of the schema, the way back. On the schema a changed block has a
  yellow dot, one the answer names a red edge.
- "Check now" runs `karkas done` as a program of its own: the window goes on, and there is one way in which the question is answered.
- A request that went to the chat (a sketch, "what is missing here", a ticket, "talk about this block") goes into the clipboard, for the chat of
  the user's AI. Nothing starts an AI from here.
- Hidden: the tabs Agents and Costs, the buttons that run tickets, the choice of models, "Who works where".
- The group "Karkas AI" is gone from the page of the connections in every mode. The sign-in stays, the library uses it.
- Project → MCP → "Who does the work" goes from one way to the other: my AI, the agents with the chosen AIs, the agents through an MCP client.

## Consequences

- Without a client that has hooks (Cursor, Codex) only the instructions ask for `kk_done`: nothing holds there.
- The check costs a build and the tests at the end of a task. The hook itself builds nothing: it reads the last answer and whether files were
  changed since.
- Sections 11 to 13 of the specification describe the modes "api" and "mcp" only.
