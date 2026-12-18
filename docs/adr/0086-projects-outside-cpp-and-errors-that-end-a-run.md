# 0086 — Blocks without api/, pages that load what exists, and errors that end no run

Status: accepted

## Context

The first web site made by Karkas's own agents (a page about pigs, `lang html css javascript`, mode `mcp`, Claude Code with
claude-sonnet-5-5) took 29 minutes, 77 sessions and $3.69 (worker $1.93, orchestrator $0.78, ask $0.67, architect $0.32). Opened with a
double click it showed black text on white and an empty gallery; the human had to say so twice. What went wrong was not the models:

1. **A ticket closed over work that was left.** A worker did its part and wrote in prose what another block still had to
   do. Nobody had to read it.
2. **The way of C++ was forced on a web page.** The architect wrote api/ headers, the human froze them, files lay in `impl/`, and
   the page linked `../../theme/impl/theme.css`. A page and a stylesheet have no header; their files are what others load.
3. **Nothing looked at what a page loads.** A missing stylesheet, or a module opened from a file (the browser refuses it), is
   no build error and no failed test.
4. **A card error was a dead end.** `karkas design` ended with errors in the cards; after that every ticket answered "fix the cards",
   and a second `karkas design "<text>"` replaced the idea of the project by the text.
5. **A block was sent once per run**, also when an approved change of its card had made its first answer void.
6. **The program gave up on what passes by itself.** A lost network ended the run, and the limit of the plan ("resets 8:20pm") was
   tried again at fixed intervals.
7. **Roles without a model entry** stopped in mode `mcp`, although the connected client answers them anyway.

## Decision

1. **`left`: what other blocks still need** (`report`: `{block, what}`, the blocks are checked, a group is refused). The ticket stays open for it: the
   orchestrator sees the list, the worker of the named block reads what is asked of it, and a block that was done may
   be sent again for it, at most twice in a run. What lies outside the scope of the ticket is said to the human. A changed block that uses
   one whose code is only the generated skeleton counts as asking for it.
2. **A project is flat outside C/C++** (`core::flat_blocks`): the files of a block lie right in `blocks/<id>/`, and the `fn` lines of
   its card are the contract. No api/ to write or to freeze, own prompts (`worker_files`, `composer_files`); a worker writes the whole
   folder of its block but the card, the pins, `tests/contract/` and `mocks/`, and reads a neighbour's file as `<block>:<file>`. The way is:
   `karkas design`, `approve L0` (writes the skeletons), `expand --all` only for groups without children, `implement all`. `implement`
   follows the links, independent blocks at the same time, then the entry block, then the stylesheet, whose agent sees the pages and
   scripts it styles. A block reads what those before it need of it (`left`); what is left broken becomes one repair ticket, what
   is still asked of a written block another ticket. Briefs, removal, merge and `karkas run` know the layout.
3. **A page project** (`core::is_page_project`: `html` and no language but JavaScript) opens from its file: the skeletons are classic
   scripts with one global per block, a stylesheet, and a page that loads them. **D11 (error)**: a page loads a file that does not exist,
   or a script with `import`/`export` as a classic one. In other projects (a server, a build step) it is a warning and holds no ticket: the
   program cannot know where their files are served. A ticket answers for the D11 it brings, or that belongs to a block it changed.
4. **An error of the cards is corrected where it appears.**
   - The architect's `report` is refused while the schema has errors it can correct: those in its scope and those it brought. At most three
     times; then the human reads them in the result. A group without children is none, its turn comes with `expand`.
   - `karkas design "<text>"` on a project that has an idea and cards keeps the idea; the text is what to change. Without a text,
     the errors are the request. The architect may write every card then, also inside groups. The ports of a frozen block change
     only through a change (C-NNNN).
   - A ticket that finds errors has the architect correct them before its first agent, while L0 is not approved or with `auto_approve`.
     Approved cards are the human's, and so are cards outside the scope of the ticket: the message names `karkas design`.
5. **An approved change frees its blocks**: their earlier answers do not count any more, and a block that was done is asked for the rest.
6. **A lost network** in the answer of a Claude Code session is tried again as ADR 0084 does it for the other clients. **The limit** is waited for
   by the clock it names, looked at again every 30 minutes (a bigger plan ends it early).
7. **`Config::role_tier`**: in mode `mcp` a role without a model entry runs on the connected client (`[models.mcp_claude]`, or its default).

## Consequences

- Types cannot be checked without headers: D03 is a warning in untyped languages, JSDoc types count, and D08 takes any test of the block.
- An existing project outside C/C++ that has `api/` and `impl/` keeps working: both are folders of the block like any other. New files go
  next to the card.
- A ticket may start with a session of the architect that nobody asked for. It is noted on the ticket with the cards it wrote.
- The page is read, not run: D11 finds what its tags load, not an error of a script. A browser check is not part of this.
- Not measured again: the numbers above are for a later comparison.
