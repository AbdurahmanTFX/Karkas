# 0126: Roles are orders for the subagents of a chat

Date: 2027-01-01. Status: accepted.

## Why

In mode tool (ADR 0123) an ordinary chat does the work, and the agents of Karkas are off. What they knew went with them: how an architect, a tester or
somebody who tries to break a repair works. The chat has subagents of its own and has to write each of them its order, though Karkas knows
most of it.

## Decision

1. **A role is a text**: who the subagent is, what it may change, what it gives back. Six come with Karkas (`templates/roles`): `architect`, `worker`,
   `tester`, `checker` (tries to break what others wrote), `finder` (the cause of a bug), `designer` (looks at the pictures).
2. **`kk_brief(role, block, task)` gives the whole order**: the role, what Karkas knows about the block, the lines the chat has to fill. No new tool: there
   are 31. Without arguments it lists the roles. `karkas brief [block] --role --task` is the same in a terminal. The order needs no
   file and no client that knows Karkas. In mode tool a block without a role is an order for the worker.
3. **Roles that write neither code nor tests** (architect, finder, designer) work on a group or the whole project too. A worker, a tester and a checker need one block.
4. **A project adds roles** in `.karkas/roles/<name>.md`, in git with the project: a head with `for`, `base`, `edits`, then the rules. `base` puts the
   rules of another role before them. A file with the name of a role that comes with Karkas takes its place, or adds to it with itself as `base`.
   A file that cannot be read is named with the reason in the list and hides no other. An unknown line in the head is such a reason: a `model:` that
   is quietly left out would be believed. When such a file has the name of a role that comes with Karkas, that role is not given either: it would
   look like the one of the project without its rules. Files that are no UTF-8 or longer than 64 KB are named as well.
5. **Claude Code gets the same roles as files** `.claude/agents/karkas-<role>.md`, in mode tool in the place of the files of the tiers. They name no
   model. Roles that change no files have `disallowedTools: Edit, Write, NotebookEdit`. A role added later gets its file with the next `kk_brief`,
   where Karkas has written files before. A file belongs to a person and is neither written nor removed when it has no line `karkas:generated`, when
   it was changed since Karkas wrote it (that line ends with a hash of the rest) or when it lies under another name than the one it was made for. A
   role whose file cannot be read keeps the subagent it had.
6. **Karkas starts nobody and chooses no model.** The instructions say that a small task needs no subagent.

## Consequences

- Modes api and mcp stay as they were: their files of the tiers, and `kk_brief` with a block alone gives the same text as before.
- `disallowedTools` keeps no subagent from writing with a shell. It is a reminder with teeth, no fence; `kk_review` shows what was changed.
- The texts are not measured: whether a chat with these roles does better than one without needs paid runs.
