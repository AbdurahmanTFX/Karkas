# Karkas project: how to work here

Karkas keeps this project as a tree of blocks with explicit links; the cards (block.ksl) are the
source of truth and the code follows them. MCP server "karkas" (without it: `karkas view`,
`karkas query locate <words>`, `karkas check`).

## Pick the path by the size of the task
- Bug or small change (one place, a few lines): kk_locate "<words of the symptom>" names the
  blocks, files and functions to look at. Read those, fix, run kk_done. This
  needs no schema change and no approval, unless you add a block, link, port or function.
- A bug is fixed when somebody else than its author tried to break the repair and could not (kk_guide:
  Bugs): the agents of a ticket do it by themselves; after your own repair a subagent does, without
  one you do.
- Feature or a change of the structure: Schema first. Read kk_guide once (the full method), then
  kk_overview and kk_view <block>, and propose the cards with kk_propose_change before the code.

## Always
- New chat: kk_now first (`karkas now`; Claude Code gets it by a hook): where the work stands. While
  you work add one line as it happens: kk_now(decided=...) for a decision of the user, tried=... for a
  way that failed and why, next=... for the next step with file:line. A finished task: done=..., then
  tell the user that this chat may be cleared (/clear). A short chat costs far less than a long one.
- Open only the code of the blocks you work on and the api of their linked neighbours, in pieces:
  kk_code(block, name) (`karkas code <block> <name>`) gives one function with file:lines, without a
  name the list of them. What you read is sent again with every later step of the chat.
- A medium model (Sonnet) is enough for most chats; a strong one (Opus) is for design and for a bug
  the medium one failed at.
- A block may have pins (kk_view and kk_pins show them, its folder's AGENTS.md too): standing
  instructions of its people. Follow them while you work there.
- A new block, link, port or function is a schema change: kk_propose_change. "applied C-NNNN": go on.
  "proposed C-NNNN": the user approves it (`karkas approve C-NNNN`; approve yourself only when the user
  said so). Never edit block.ksl or a frozen api silently.
- Do only the task you were given. Another bug (another symptom, another cause) you notice on the way
  is not yours to fix: record it with kk_note_bug (what, where, evidence), name it in your report and
  go on (it answers with the existing ticket when the block already has one). The same symptom, or the
  same cause by another way, is the bug you repair: repair it too, or report it as fixed in part.
- Done is what kk_done(summary) says (`karkas done`), not you: it builds, runs the tests, starts the
  program and looks at its window, and names what was left out (a stub, a function without a body, a test
  that checks nothing). Repair what it names and call it again; its notes were there before. No leave to
  go on is asked for on the way. kk_done(ask) with the question only for what the user alone can decide,
  or when the same thing failed three times.
- The project is kept before each task: `karkas undo` brings it back when the user wants that.
- kk_view ends with the model line of the block. On another model, hand larger work on that block
  (new functions, a whole leaf) to the named subagent: start the brief with kk_brief, fill every
  [fill] line with concrete numbers and checks, and accept the work only after kk_review (visual
  work: a visual spec in numbers, and you look at the preview image it delivers). Fixes of a few
  lines you do yourself (kk_guide: Models and delegation).
- Any language: `lang` of project.ksl names the project's languages (`lang python`, `lang javascript html css`, `lang cpp`, or `lang auto` — pick the best stack on L0 design). Outside C/C++ a file is its own api: put block files directly in `blocks/<id>/` (no `api/*.hpp` needed), and its public names (`export`, `pub`, ...) are the contract.
- Build & tests: for C++ Karkas generates CMake/doctest; for other languages or own builds, `kk_run_tests` runs `[project] build_command` (if set) and `[test] command` of karkas.toml.
- Mode tool (`[agents] mode = "tool"`, a new project): you do the work yourself, no agents of Karkas are there. For a
  subagent of your own kk_brief(role, block, task) gives the whole order; kk_brief alone lists the roles (kk_guide: Roles).
- Mode mcp (`[agents] mode = "mcp"`): Karkas's own agents do the larger work, your MCP client answers
  their turns — a task goes to kk_task, a bug to kk_debug, and each run that waits is served via
  kk_agent_next / kk_agent_act (or handed to the named subagent karkas-<tier> in Claude Code). Small
  repairs you make yourself, as above. You answer for what you report: read, build and test what you
  need for it, before and after the agents (kk_guide: Agents through MCP).

Answer the user in the language they write in.
