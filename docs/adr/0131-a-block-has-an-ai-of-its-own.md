# 0131: A block can have an AI of its own

Date: 2027-01-01. Status: accepted. Takes the place of the choice by block of ADR 0011 while the agents are off (ADR 0128).

## Why

The user, of the schema: "can one not choose one of the connected AIs for each block here? Only the new mode stays, but a separate AI can still be chosen for
each block, and the remarks stay." With the agents switched off the choice had gone, since nobody would have obeyed it.

## Decision

1. **Where**: `[blocks]` of karkas.toml, `shop = "claude:sonnet"` or `shop = "codex"`, for the block and everything inside it; `[effort.blocks]` how much it thinks. The name is
   that of the client and needs no section of its own. A model behind a key, from the old modes, is none of them (`kk/project/block_ai.hpp`).
2. **In the window**: a button over the schema, "AI of the block..." in the menu of a block, and the page "Who works where" with its part by block. The lists hold the
   connected AIs with their models.
3. **What follows from it.** The person opens that AI with the block as its task and its model. And the AI the person talks to reads in `kk_view` and `kk_brief` whose block it is:
   `karkas hand <block> "<task>"` lets the other one do the work in a run of its own, with the right to change files and to use the tools of Karkas, and gives back its answer and
   the files that changed. Before it the project is kept, `karkas undo` brings it back.
4. An AI that got a block hands nothing on. One works at a time: the way back is that of the whole project, and would take the work of a second one with it.
5. Its run is a part of the work of who handed it on: neither `karkas hand` nor what the AI does in it (its hook, its server) begins the work anew for
   `kk_done`. It ends with the terminal it was started in.

## Consequences

- A run of `karkas hand` spends the subscription of that AI. It starts only for a block the person gave to it.
- Cursor, Windsurf and VS Code work only with somebody in front of them: for their blocks the other AI is told to ask the person.
- Karkas does not stop an AI that writes in a block of another one; it says whose it is. What changed is seen on the schema.
- The command lines of Codex, Gemini and Qwen are from their documents, none of them is installed where this was written.
