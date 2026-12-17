# 0060 — Clustering of imports: big folders cut into groups of modules that use each other

Status: accepted (branch nightly; extends ADR 0009, uses ADR 0058)

## Context

`karkas import` turns folders into groups and file pairs into leaves (ADR 0009). ADR 0009 and the progress
notes list what it does not do: a big folder (40 modules side by side) stays one group of 40 leaves,
far beyond the 2–9 children a group should have (3.1). Research on architecture recovery (comparison of
methods on Bash, ITK, Chromium; SARIF; SemRef) agrees: build a graph from the code's dependencies, cut it
by communities, then let a model name and adjust the parts. The cut needs no model.

## Decision

- **Leiden in `kk_core`** (`kk/core/cluster.hpp`): local moving, refinement inside each community,
  aggregation, repeated until nothing changes (Traag, Waltman, van Eck 2019). Own code, no dependency:
  `libleidenalg` is GPL-3.0 and needs igraph — compatible with AGPL, but code under someone else's GPL
  cannot be licensed again, and a dependency needs an ADR. Deterministic: nodes are visited in order, ties
  keep the current community, then the lowest number. A final split of each community into its connected
  parts guarantees connected groups even when the loop stops early. `modularity()` measures a cut.
- **In the import**: a folder with at least 12 modules or 3000 lines (and at least 4 modules) is cut. The
  graph: includes (weight 1), calls (2), and a shared first name word of 3+ letters (0.5, like the name
  similarity of SARIF). Every community of 2+ modules becomes a sub-group, named by the first word its
  modules share, else by its most connected module; single modules stay in the folder. The whole import is
  still one `@change` the human approves; `karkas import --no-cluster` keeps folders whole, and the plan
  lists every folder it cut.
- **For a schema that exists already**: `karkas hsgm cluster <group>` proposes how the group's children
  would split (links lifted to the children: calls, data, events and state 2, use 1, the same name rule) and
  prints an edit script (`add-group`, `move`) for `karkas edit batch`; nothing is changed by the command.
- **Not here (experiments, postponed)**: measuring the cuts against reference architectures (MoJoFM, a2a,
  ARI of ADR 0058) and tuning weights and thresholds on them; the names and purposes of the new groups are
  the job of `karkas adapt` (next ADR).

## Consequences

- Imports of big flat folders get groups of a readable size; small projects are imported as before.
- Group names from clustering are placeholders ("<word>", "<module>"); the human or `adapt` renames them.
