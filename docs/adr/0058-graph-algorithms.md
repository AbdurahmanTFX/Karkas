# 0058 — Graph algorithms: transitive links, dominators, cut points, rank, partition metrics

Status: accepted (branch nightly; extends ADR 0049)

## Context

The schema is a graph, and some classic graph algorithms answer questions people and agents ask about it
every day, with no model and in milliseconds:

- Which links say nothing new? A link a→c is implied when a→b→c already exists; a picture without such
  links is easier to read (transitive reduction, Aho, Garey, Ullman 1972).
- Which blocks does everything pass through? Every dependency path from the entry block to X goes through
  D: D dominates X, a bottleneck worth a guarantee and a test (dominator tree, Cooper, Harvey, Kennedy,
  "A Simple, Fast Dominance Algorithm").
- Which blocks or links hold the schema together? Removing an articulation point or a bridge splits it.
- Which blocks matter most? Rank by who depends on whom (PageRank), the way Aider ranks its repository map;
  a tie-breaker when a search finds several equally good blocks.
- How close is one cut of a project into blocks to another? Needed by the clustering of imports (next
  ADR) and by any comparison of schemas: modularity of the cut (TurboMQ, Mitchell and Mancoridis), the
  number of moves and joins between two cuts (MoJo, Tzerpos and Holt; optimal algorithm by Wen and
  Tzerpos), its normalized form MoJoFM, and the adjusted Rand index.

None of this existed in the repository (checked on v0.2.1): Tarjan (W05, `libs/hsgm/src/graph.cpp`) and
Kahn (`libs/core/src/schema.cpp`) did. The field `dominated` of `kk/hsgm/diag.hpp` means something else
(nested columns of the detection matrix).

## Decision

- **A small graph toolkit in `kk_core`** (`kk/core/graph.hpp`): every library already depends on the core,
  so the import (`kk_code`), the index, the measurements and the GUI use it without new links. Pure,
  deterministic functions over `Digraph` (adjacency lists, sorted, no duplicates, no self loops):
  - `transitive_edges`: the edges implied by a longer path. Computed on the condensation, so that cycles do
    not make every edge of a cycle look implied: an edge inside a strongly connected component is never
    reported, an edge between two components is reported when its component edge is implied. Removing
    all reported edges keeps every reachability.
  - `immediate_dominators(g, root)`: Cooper–Harvey–Kennedy over the reverse postorder; the root is its
    own dominator, unreachable nodes get -1.
  - `cut_points(g)`: articulation points and bridges of the undirected view (iterative, no recursion).
  - `pagerank(g)`: power iteration, damping 0.85, dangling nodes spread evenly, at most 100 rounds or a
    change below 1e-10.
- **Partition metrics in `kk_core`** (`kk/core/partition.hpp`), a partition being one cluster number per
  item: `turbo_mq`, `mojo_moves` (mno(A, B): moves and joins that turn A into B), `mojo` (the smaller of
  both directions), `mojofm(a, reference)` (percent, 100 = identical), `adjusted_rand`. MoJo is computed
  by the optimal algorithm (moves = items outside their cluster's best target, joins = clusters minus a
  maximum matching on the best targets); the tests check it and the MoJoFM normalizer against an
  exhaustive search over all partitions of small sets.
- **`karkas hsgm structure`**: a new read-only measurement of the code blocks — transitive links of the
  drawn graph, dominators of the dependency graph from the entry block, articulation points and bridges,
  the top of the rank — with the assumptions it rests on, and one line in `karkas hsgm`.
- **GUI**: a toggle "Hide transitive links" (schema toolbar and View menu) hides the links of the current
  view whose pair of blocks is implied by the other links of that view; nothing is removed from the schema.
- **`kk_locate`**: blocks with equal scores are ordered by rank (more depended upon first), then as before.

Not in this ADR: a2a (needs the architecture-to-architecture transform of its paper), measurements
against reference architectures and anything that runs a model — the experiments are postponed.

## Consequences

- The schema and its files are never changed by these algorithms; only views, answers and measurements.
- `karkas hsgm` gains one line; `kk_locate` may order equally scored blocks differently than before.
