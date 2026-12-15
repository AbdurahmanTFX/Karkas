# 0069 — Nested delegation: a member gives part of their blocks on

Status: accepted (branch nightly)

## Context

A member who owns a group (say `dsp`) may want help on part of it. Team mode (ADR 0065) should work one
level down without anything new for the organizer: the member is the organizer of their own blocks.

## Decision

- In a member's workspace the same commands work: `karkas team init|member|assign|export|verify|accept`
  with a `team.ksl` of the workspace. `assign` (CLI and GUI) refuses a block that is not the member's
  (`core::nested_assign_problem`): one gives on only one's own blocks.
- A sub-member's workspace is exported from the member's workspace: the sub-member's blocks, and read-only
  what they rely on (the member's other blocks and the member's read-only neighbours alike).
- Verification in a workspace counts only the workspace's own blocks (`core::workspace_issues`, the same
  filter `karkas check` uses there): the neighbours in it are cards and api without the rest.
- The work climbs back: the member accepts the sub-member's bundle into their `integration`, merges it, and
  submits as usual; the organizer's verification sees the sub-member's changes inside the member's blocks.
- A member's `team.ksl` is their own: the organizer's verification ignores it (it never changes the
  organizer's team.ksl), like the workspace manifest.

## Consequences

- Any depth works the same way; each level sees only its own blocks and what they rely on.
