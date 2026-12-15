# 0065 — Team mode through git: assignments, boundaries, workspaces, bundles

Status: accepted (branch nightly)

## Context

An organizer wants to hand parts of a project to other people (each with their own AI) without giving
them the whole repository, and to take their work back safely: only their files, no silent change of what
other blocks rely on, and the project still passing its checks. Karkas Hub will automate this later; the
same mechanics must work with plain git between people, without a server (plan D7).

## Decision

- **team.ksl** at the project root, one `@team <project>` record: `organizer <name>`, `member <name>
  [owner|observer]`, `assign <block> <member> [date]`. Rules (E13 in `karkas check`): the block exists, is
  not the project, is not and holds no shared or entry block (they stay with the organizer), the member
  exists and owns (observers do not), and assignments do not overlap.
- **Boundary of a subtree S** (deterministic, `core::boundary_of`): links with one end inside S. The
  supplier of a link is the side others rely on (the out port of data and events, the callee of a call,
  the shared block of a use; state binds both). An inside supplier is **exported**; an outside supplier is
  **foreign** (given read-only). The **boundary hash** covers the exported blocks' port and inv lines and
  their `api/` files; their `api/` and `tests/contract/` are **frozen**.
- **Workspace** (`karkas team export <member> --to <dir>`): the subtree (everything in its folders),
  read-only the foreign blocks' cards and `api/`, the cards of the groups above (to show a tree), the
  project files and build files, the remarks and requests about the subtree, and `.karkas/workspace.ksl`
  (member, own roots, foreign blocks, base commit, boundary hash and exported list per root). It is its own
  git repository with one commit tagged `karkas-base`. In a workspace `karkas check` reports only the
  member's blocks: the neighbours there are cards without the rest of the project.
- **Back**: `karkas team submit` packs the member's commits as a git bundle (`.kkbundle`). `karkas team
  verify <bundle> [--json]` clones it and refuses changes outside the member's write folders, changes to
  frozen files, a changed boundary hash (a contract change needs an approved `@change` first), and errors
  of the checks of the project with the change (applied in a scratch `git worktree`); it warns about text
  that looks like a key and about a project that moved on. `karkas team accept` commits it to
  `refs/heads/integration` through a temporary index (author: the member, committer: the organizer): the
  organizer's working tree and index are never touched; they run the full tests and merge.
- `karkas team init|member|assign|unassign|list|paths [--json]|export|update|status|submit|verify|accept`.
  The workflow lives in `libs/code` (`kk/code/team.hpp`), tested with git on the reference project.
- Git runs with the user's environment (not the cleaned one of agents: it drops names with "auth", and
  `GIT_AUTHOR_*` must reach git).

- **Delegated tickets**: a descent that reaches a block a member owns stops there: the trail gets
  `L<n> delegate at=<assigned block> to=<member>`, the ticket the new status `delegated`, and no worker runs.
  The ticket goes with the member's workspace (export and update), and the member's answers to it, to
  remarks on their blocks and to requests to or from them come back in the bundle (verify allows exactly
  those files besides the member's folders).
- **GUI**: the member's initial on assigned blocks, "Assigned to <member>" in the inspector, the delegated
  status in the ticket list.

- **GUI, team in the inspector**: the project's TEAM section (start a team, members and their blocks, add
  a member); on a block: assign it to a member, take it back, and "What <member> gets" — the boundary
  (exported, relied on, hash) and the files they write, find frozen and read: the member's view, computed
  as `karkas team export` computes it.

Later: building a workspace against generated stubs of its neighbours, and blocks whose files live outside
their folders (imported projects).

## Consequences

- Two people can split a project today with nothing but git and a file transfer; the Hub will use the same
  `paths --json` and `verify --json`.
