# 0053 — removal_impact: a dry run of removing a block or a link

Status: accepted (extends 7.3 queries, 15.3 MCP tools)

## Context

kk_dependents answers "who depends on the interface of a block", from the links of the cards. Before a
block or a link is removed that is not enough: the code outside may include or call the block without a
card saying so (an entry block, a mock, an integration test), and removing one link can leave code that
another link still allows. The orchestrator wrote such changes from the cards alone and learned what broke
from the build. LikeC4's MCP server has a `removal-impact` dry run of its model; Karkas has the checks to do
the same for cards and code.

## Decision

- `Index::removal_impact(target, kind, analyzer)` takes a block id, or `a->b` for the links from a's subtree to
  b's (`kind` limits them to one kind). It copies the schema of the last update, removes the target, and
  runs the same checks as `karkas check` on both copies: `core::check_schema` and, with an analyzer, D01–D09 on
  the cached code facts. Only the issues the copy adds are shown.
- A removed block takes its subtree and its files. The links declared in other cards that point into it are
  removed from those cards too (the clean change), so the new issues are the ones the change does not settle.
  The code outside that includes, imports or calls it is listed from the resolved references of the check
  (its files are gone, so the analyzer would not see the break). Open tickets on it are named.
- A removed link drops its declaration: a call, use or state line goes, a data/event `in` port keeps its name
  and type without `from=`. The D02/D09 issues then say which code needed it, including when another link
  still allows it (no issue).
- The answer ends with the change diff (`- @block`, `~ @block` with `-`/`+` lines) that kk_propose_change takes,
  and a verdict: `safe` or `breaks:` with the counts.
- Not news of the change and left out: `D07 W` (the program writes CMakeLists.txt again after an approval) and
  `D06` of files in the folders of removed blocks.
- Nothing is written: no card, no code, no table. Facts a file lacks in the cache are analyzed and not cached.
- Offered as kk_removal_impact (MCP), `karkas query removal_impact <block>|<a->b>|<a> <b> [--kind]` and the
  orchestrator's tool `removal_impact`. The orchestrator prompt says to call it before a change that removes
  a block or a link and to put the blocks whose code still uses it into `next`.

## Consequences

- One more tool for the orchestrator (about 60 tokens of definition per run) and for an MCP client.
- The answer is as good as the checks: a use of the block that no check sees (a string, a dynamic load) is not
  listed. D09 is a heuristic, as everywhere.
- Two full checks per call; on a large imported project that is about a second.
