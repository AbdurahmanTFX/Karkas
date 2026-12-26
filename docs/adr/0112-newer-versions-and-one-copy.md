# 0112 — A block of the library is renewed and tidied by a change; the project remembers what was laid

Status: accepted, 2026-12-26 (C-0098, point 3 and what was open in ADR 0105)

## Context

The window told of a newer version of a block and could not bring it. A block that came along with another one stayed for ever, also when nothing used it any more. Whether the code of a taken block had been changed by its people nobody knew, so nothing
could be replaced without a risk.

## Decision

1. **The project remembers what was laid**: `.karkas/library.json` has for each taken block its node, version, variant and the sums of the files as they came. It goes into git with the project. A block taken before this file is recorded when its code
   is exactly that of the version its card names.
2. **`karkas shop renew [<block>...]`** proposes the change that brings the newest version; laying the code when it is approved replaces only files that are as they came. Changed code stays, and it is said which; `--anyway` for blocks that are named
   replaces it. Files the new version no longer has go.
3. **One copy of a block in a project.** A taken block uses the one that is there. When it needs a newer version, that one is renewed in the same change; where its code was changed here, it is said before anything is taken. Two cards with the same node
   are a warning of the check (W15).
4. **`karkas shop tidy`** proposes to take out what came along and is used by nobody any more. What a person asked for stays, always. The card says which it is: `note came with <block>`.
5. **Everything of it is a change** that waits for its approval, in the window too: "Renew in the project" and "Remove" stand where the news of the library are.

## Consequences

- The project works without the file: it is made anew where the code is untouched, elsewhere the code counts as changed.
- The tests of the program say whether a newer version fits; Karkas does not run them by itself after renewing.
