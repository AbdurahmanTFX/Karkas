# 0066 — Team projects on Karkas Hub (the client side)

Status: accepted (branch nightly)

## Context

Team mode through git (ADR 0065) needs the organizer to export workspaces and pass bundles around by hand.
Karkas Hub (a separate, closed service) does the same automatically: it keeps the organizer's repository and
one repository per member, refreshes them, and checks every push. The open client needs commands for it, and
git must reach the Hub without a token written into any repository.

## Decision

- `karkas hub publish [--name]` (organizer): creates the project on the Hub, adds the git remote `hub`, and
  pushes. `invite <project> <email> [--observer]`, `members`, `assign <project> <block> <member>`,
  `unassign`, `submissions`. `join <code>` and `open <project> [--to]` (member): clone their workspace.
  `projects` lists both kinds.
- **Credentials**: the repositories get `credential.<hub>.helper = karkas hub git-credential`, which answers
  git's `get` with the login's token only for the Hub's host (no token in `.git/config`, no global git
  setting touched).
- **Calls**: `llm::hub_api` (method, path, JSON, login); `HttpRequest::method` lets the curl transport send
  PUT and DELETE.
- The server side (projects, projections, verification of pushes by `karkas team verify` / `accept`,
  notifications) is in the Hub; the protocol is in `docs/hub-protocol.md`, "Team projects".

- GUI: the Run menu publishes the project and lists the Hub projects through the chat (with a Hub address
  only; without one the entries say the Hub is not available yet).

Later: opening a member's workspace from the GUI, notifications in the GUI, messages synced without a git
round trip.
