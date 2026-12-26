# 0118 — An AI searches the library of the internet, not only what lies on this computer

Status: accepted, 2026-12-26 (C-0106 to C-0108)

## Context

Every search for a ready block reads the folder of the library on this computer (ADR 0105, 0116). That folder is filled by `karkas shop update` or the arrows in the window. An agent that asked `kk_shop` therefore saw what the last update had brought: nothing on a new
computer, and never the block somebody published an hour ago. It could not know that either.

## Decision

1. **Before somebody looks, what is new is brought.** `shop::freshen` reads the signed catalogue and brings what is new or newer, then the search runs over the folder as before: by words, functions, guarantees and joins, without a second search on a server that would find other things. It stands before
   `kk_shop` of the MCP server and of the chat, before the architect is offered the blocks, before `karkas shop ask` ("Find with AI" in the window), and before `shop find`, `list`, `show`, `take` and `renew` in a terminal.
2. **For whoever is signed in** to the library that `[shop] library` names, as the window does it (ADR 0110, 0116). Nobody else's Karkas asks the internet by itself.
3. **The answer says what was looked through**, in its last line: the library as it is in the internet with its number and date, or only the blocks on this computer and why (nobody is signed in, switched off, no internet). An agent that finds nothing knows whether there is more to look in.
4. **Seldom and short**: at most once in ten minutes; after a failure again a minute later; a file may take 15 seconds; eight blocks come beside each other. `looked.json` in the folder keeps when and what came of it, for every program of this computer; a lock keeps two of them from filling it at once.
5. **A folder no library filled is left alone**: blocks without a `library.json` beside them were put there by a person or belong to a repository, and `update` refuses to write over them.

## Consequences

- Nothing of the project or of what is looked for goes to the server: it sees that somebody reads the catalogue and which files.
- Nothing is believed that the key of the library did not sign; without the internet all goes on with the blocks that are here.
- The first search on a new computer waits for the whole library, some seconds; later ones for one file, or for nothing.
- The code of a project is not touched: a newer version comes into it by `renew` and an approval, as before.
