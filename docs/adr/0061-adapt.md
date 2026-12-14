# 0061 — karkas adapt: the architect makes an imported schema meaningful

Status: accepted (branch nightly; extends ADR 0009, 0060)

## Context

An import (ADR 0009) and its clustering (ADR 0060) give a correct skeleton without meaning: purposes are the
first comment of a file or a placeholder ("code of src/x.cpp"), names come from folders and files, clusters
get placeholder names, and no block has guarantees. ADR 0009 planned a `--describe` with a model; the
roadmap makes this the main routine a model does for the schema (and the job of the paid schema AI).

## Decision

- **`karkas adapt [group|all] [--direct] [--apply] [--dry-run]`** (`Engine::adapt`): groups top down (the top
  level first), one architect run per group, role name `adapt` (tier from `[roles] adapt`, default strong).
- **What the run sees**: the group's view, then per child its kind, purpose (placeholders marked), files and
  public names, plus the group's pins. Agent mode adds `view` and a read-only `read_file` of the files of the
  blocks inside the group; direct mode has nothing but the terminal tool, so one answer per group (cheaper,
  and the shape a small model with constrained output handles best).
- **What it answers** (`submit_adaptation`): an edit script — `purpose`, `rename`, `add-group`, `move` — and
  guarantees `inv <block> <text>`. Links are never touched: they come from the code.
- **What Karkas keeps**: only edits of the group's own children (`move` only into the group or a group inside
  it); every dropped line is named in the answer. Guarantees of leaves and shared blocks inside the group
  become one proposed change `C-NNNN` for the human. The edit script is written to
  `.karkas/adapt/<time>-<group>.edit` for `karkas edit batch`; with `--apply` each group's script is applied
  before the groups inside it are adapted (a later group renamed or moved by an earlier edit is skipped).
- **Estimate first**: the command prints the groups and the estimated input tokens of their first requests;
  `--dry-run` stops there.

Later: the GUI button after an import, parallel runs of independent groups, and the direct mode on the
schema AI with output constrained by the KSL grammar (experiments, postponed).

## Consequences

- Purposes, names, sub-groups and guarantees of an imported project come from one command, and nothing
  changes without a human applying the script or approving the guarantees.
