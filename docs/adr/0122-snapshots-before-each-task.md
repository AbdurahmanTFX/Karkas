# 0122. The project before each task is kept, and one step brings it back

Date: 2026-12-31. Status: accepted.

## Context

for-birthday (2026-12-26/27): an AI replaced the scenes of a working game by stubs. Nobody had committed, git had nothing to go back to, and
the game had to be put together again from the records of the agents. A person who does not know git has no undo at all.

## Decision

- `edit.copies.snapshot` keeps the files that git does not leave out, with the cards and tickets, before each task: by the hook of the client in
  mode tool (ADR 0123), by `karkas snapshot`, and before every undo. For a client without hooks (Cursor, Codex) the MCP server does it before
  the first call of a chat and before the first one after a check that passed.
- What a language makes for itself (`__pycache__`, `node_modules`, `.venv`, any folder with a `CACHEDIR.TAG`) stays out even when nobody told git,
  unless somebody added it to git.
- They lie outside of the project, in `<data folder>/karkas/snapshots/<hash of the folder's path>/`, readable by their owner alone: nothing
  that is done to the project, `git clean` too, reaches them. A file is kept once, by the hash of what is in it.
- 20 snapshots; no file over 50 MB. Such a file is named, never changed and never deleted by an undo, and so is one nobody may read or whose
  name cannot be written down. The first to go is a snapshot the next one holds as it is (questions between two pieces of work), then the
  oldest. Who asks for one that is gone gets the next.
- git may leave a file out only since the snapshot. What is there of it is kept too before an undo writes over it. When an undo changes the rules
  of git they come first, and a file that the old rules leave out stays: it was there before, and no snapshot tells of it.
- A copy is read and its hash compared before an undo touches anything.
- `karkas undo` goes back to the newest snapshot the project differs from. What was there is kept first; when that cannot be done nothing is
  changed. A second `karkas undo` goes one further back and not into what the first one left behind.
- What the window and the chats remember of themselves (places of blocks, the talk, `now`) is no part of it.
- What connects an AI to the project (`.mcp.json`, `.claude/settings.json` and the like) and was made after a snapshot stays: an undo that took it
  away would take the next snapshot away too, silently. What a snapshot holds of these files comes back like the rest.

## Consequences

- A message whose project could not be kept says so to the person in the chat.
- A project that lost its `project.ksl`, or everything, is found by the folder somebody stands in.
- git is not used and not touched: no commits, no stash, no branch nobody asked for. It is only asked which files belong to the project.
- A file with secrets that git does not leave out is copied into the data folder of the same user.
- The same snapshots are the "before" of `karkas done`.
