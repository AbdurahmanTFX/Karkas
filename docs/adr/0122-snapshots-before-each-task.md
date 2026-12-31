# 0122. The project before each task is kept, and one step brings it back

Date: 2026-12-31. Status: accepted.

## Context

for-birthday (2026-12-26/27): an AI replaced the scenes of a working game by stubs. Nobody had committed, git had nothing to go back to, and
the game had to be put together again from the records of the agents. A person who does not know git has no undo at all.

## Decision

- `edit.copies.snapshot` keeps the files that git does not leave out, with the cards and tickets, before each task: by the hook of the client in
  mode tool (ADR 0123), by `karkas snapshot`, and before every undo.
- They lie outside of the project, in `<data folder>/karkas/snapshots/<hash of the folder's path>/`, readable by their owner alone: nothing
  that is done to the project, `git clean` too, reaches them. A file is kept once, by the hash of what is in it.
- 20 snapshots; no file over 50 MB. Such a file is named, never changed and never deleted by an undo.
- `karkas undo` goes back to the newest snapshot the project differs from. What was there is kept first; when that cannot be done nothing is
  changed. A second `karkas undo` goes one further back and not into what the first one left behind.
- What the window and the chats remember of themselves (places of blocks, the talk, `now`) is no part of it.
- What connects an AI to the project (`.mcp.json`, `.claude/settings.json` and the like) and was made after a snapshot stays: an undo that took it
  away would take the next snapshot away too, silently. What a snapshot holds of these files comes back like the rest.

## Consequences

- git is not used and not touched: no commits, no stash, no branch nobody asked for. It is only asked which files belong to the project.
- A file with secrets that git does not leave out is copied into the data folder of the same user.
- The same snapshots are the "before" of `karkas done`.
