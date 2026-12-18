# 0087 — Where the work stands, for a chat that starts anew

Status: accepted

## Context

A model keeps nothing between its calls: each one sends the whole chat again, so a chat costs about calls x size. Measured on
2026-12-18: the chat that worked on Karkas made 347 calls and read 78.5M tokens from the cache, about 233K a call; all agents of a whole
site run together read 1.8M. Clearing the chat after each task makes it cheap, but then the next chat has to find out again what the project
is, what is broken, what the user decided and what was tried. A summary written by the model costs tokens itself and is out of
date after the next edit.

## Decision

1. **`Index::now()` makes the digest from what Karkas knows**, without a model: `goal` (idea), `rule`, `state` (blocks by status, errors of the
   check, tests and whether they are older than the code), `waits` (changes for the user's approval), `ticket` (open ones: where they are,
   what they wait for), `closed` (the last two), `see` (file and line of errors and failing tests), `changed` (files of the blocks written
   since the last finished task), and the top-level blocks with their links. `karkas now` prints it, `kk_now` returns it.
2. **What only the working model knows it adds itself, one line when it happens**: `decided`, `tried`, `next`, `done` (`kk_now(tried=...)`, `karkas now
   --tried ...`). They are in `.karkas/now.ksl`: 8 lines of `decided` and of `tried`, 3 of `done`, one `next`, 240 bytes a line. `done` ends a
   task and clears `tried` and `next`. The answer to a new line is the word "noted". What failed in an open ticket is taken from its trail.
3. **A line about a ticket that closed since is left out** (`tried`, `next`); a decision stays. Without a `next` the program names one: the change
   to approve, the errors, the failing tests, the ticket that is ready.
4. **At most 3000 bytes.** What can be asked for again gives way first: the purposes of the blocks, the rules and closed tickets, `done`, the map of the
   blocks; then the oldest of `decided` and `tried`, and the digest says how many. State, open tickets and `next` stay.
5. **A SessionStart hook of Claude Code** puts it into each new chat (`startup|clear|compact`; a resumed chat has it already). `karkas ai connect
   claude` merges it into the project's `.claude/settings.json`, in the order of the user's file, and `disconnect` takes it out. Not into
   `settings.local.json`: the sessions Karkas starts for its agents read that one (`--setting-sources local`). A file that is not plain JSON
   is not touched; the command is named instead.
6. **The end of a task is the border**: `kk_now(done=...)` and the result of a closed ticket tell the client to say that the chat may be cleared.

## Where the decisions of the user come from

From the `rule` lines of project.ksl, which bind every block, and from `decided`, which holds what was said in a chat. A decision that should
bind for good belongs in a `rule` or an ADR: `.karkas/now.ksl` is the state of one person's work, keeps eight, and stays out of git in new projects.

## Consequences

- An MCP server cannot clear the chat of its client. The user does it; Karkas says when.
- A digest that leaves out something important costs a second search. `see`, `changed` and `tried` are there against that; whether it pays is to be
  measured on real chats.
- Projects connected before this get the hook with `karkas ai connect claude` once more (`--keep-mode` leaves the mode).
- The chat of karkas-gui does not use it yet.
