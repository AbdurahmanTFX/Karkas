# What there is already: tools that help an agent find the place

Read on 2026-12-23 for the step S1.0 of the plan ([ADR 0095](../adr/0095-formulas-of-parts.md)). Every row has a link to the tool's own page, repository or paper. Numbers are
what the authors publish about themselves unless a row says "independent". What has no such source is marked **not verified**. No tool was installed or run for this page.

## In short

- **Nobody was found who does the whole**: a model writes what a small part of the code guarantees in a closed vocabulary, a program without a model compares a task with it, the formula of
  a group is put together from its parts, and a change asks again only about the guarantees whose code changed.
- **Each piece exists somewhere.** The closest are RPG-Encoder (Microsoft: a model writes in words what each function is for, a change updates only what the commit touched), Executable Code
  Knowledge (contracts beside the code, hashes of the code say when they are behind), Reversa and Tessl (specifications of existing code, linked with tests), and the old one: matching
  of specifications by Zaremski and Wing.
- **The outside index of the trial (side G) is CodeGraph.** [Why](#side-g-of-the-trial).
- **What the measurements of others teach the trial**: [below](#what-their-measurements-say-for-ours). The most important: an index can save calls and tokens and not money, and can cost
  quality, so solved tasks have to be counted, not only tokens.

## Open indexes of the code for agents

"In our trial": would it run on this computer, over MCP, on C++.

| tool | what it indexes, how the agent searches | contracts written by a model | MCP, licence | published measurements | in our trial |
|---|---|---|---|---|---|
| [CodeGraph](https://github.com/colbymchenry/codegraph) | Symbols, calls, imports, routes by tree-sitter into SQLite with full-text search. One tool, `codegraph_explore`: the source of the symbols, the paths between them, what a change reaches | no | yes, MIT, local, no key | 7 repositories, one question each, 4 runs, Claude Opus 4.8: 88 % fewer calls, 62 % fewer tokens, 44 % cheaper; it leaves about 80 % more context in the window ([README](https://github.com/colbymchenry/codegraph#benchmark-results)). Independent: below | yes, C and C++ |
| [Serena](https://github.com/oraios/serena) | Nothing of its own: a language server answers (definitions, references, renames), over 40 languages | no | yes; the application GPL-3.0-or-later since version 2, the library MIT; the JetBrains backend is paid | what agents say of it after about 20 tasks ([evaluation](https://oraios.github.io/serena/04-evaluation/000_evaluation-intro.html)), no numbers | yes; for C++ it needs clangd and a compilation database (**not verified**) |
| [codebase-memory-mcp](https://github.com/DeusData/codebase-memory-mcp) | A graph by tree-sitter and its own type resolution; search by names, text, embeddings that come with it; queries in a part of Cypher | no | yes, 17 tools, MIT, one binary, local | [preprint](https://arxiv.org/abs/2603.27277), 31 repositories: 10 times fewer tokens, 2.1 times fewer calls, **quality of the answers 83 % against 92 %** of an agent that reads files | yes, C and C++ |
| [Graphify](https://github.com/Graphify-Labs/graphify) | A graph of code by tree-sitter without a model; documents, pictures and video by a model; communities; notes `WHY:` and decision records linked with the code | no | yes, Apache-2.0, local or [hosted](https://graphify.com/pricing) (free for 3 repositories, then $10 a month) | [its page](https://github.com/Graphify-Labs/graphify/blob/HEAD/BENCHMARKS.md): mostly memory of conversations; code: 6 questions on one repository, facts covered 82.0 % against 70.8 % with grep, about 140,000 tokens a question | yes, C and C++ |
| [RPG-Encoder, CoderMind](https://github.com/microsoft/RPG-ZeroRepo) | A model writes for every function a phrase that says what it is for, puts the phrases into a tree of features and joins it with the graph of dependencies. The agent looks for a phrase (BM25) and walks the graph | **not contracts, but phrases of features**; for search and for planning | yes, MIT; needs a model for the index | [paper](https://arxiv.org/abs/2602.02084): 93.7 % Acc@5 on SWE-bench Verified; keeping the index up to date costs 95.7 % less than making it anew | no: Python, other languages are "upcoming" |
| [Aider, repository map](https://aider.chat/docs/repomap.html) | Signatures of the symbols that are referred to most, ranked by a graph, 1,000 tokens by default, put into every request | no | no MCP server (**not verified**), Apache-2.0 | none for the map alone | no: it is part of another agent |
| [LocAgent](https://github.com/gersteinlab/LocAgent) | Files, classes, functions with imports, calls, inheritance; an agent walks the graph; BM25 | no | no, Apache-2.0 | [paper](https://arxiv.org/abs/2503.09089): up to 92.7 % at the file level, about 86 % cheaper with a small fine-tuned model | no: Python only |
| [RepoGraph](https://github.com/ozyyshr/RepoGraph) | Lines of definitions and references; one more command for an agent | no | no, Apache-2.0 | [paper](https://arxiv.org/abs/2410.14684): helps four agents on SWE-bench | no: Python |
| [CodexGraph](https://arxiv.org/abs/2408.03910) | The code in a graph database; a model writes the queries | no | no (**not verified**), Apache-2.0 | three benchmarks, "competitive" | no |

## Commercial assistants

What they say of navigation, and whether they have specifications.

| product | what it indexes, how the agent searches | specifications, contracts | MCP, price | published measurements |
|---|---|---|---|---|
| [Sourcegraph](https://sourcegraph.com/docs/api/mcp) | Text search, search by meaning (`nls_search`) and exact navigation; Deep Search is an agent with these tools ([docs](https://sourcegraph.com/docs/deep-search)) | none named | yes; from [$16,000 a year](https://sourcegraph.com/pricing) | none found |
| [Amp](https://ampcode.com/docs/tools) | Searches the workspace by tools; no index of the code is named | none named | a client of MCP; [$20 a month](https://ampcode.com/pricing), a free tier | none found |
| [Cursor, now Grok Build](https://cursor.com/docs/context/semantic-search) | An own index for exact search on the user's machine; its page of November 2026 says **no embeddings of the code are kept**. A year before, [its article](https://cursor.com/blog/semsearch) praised them | none named | a client of MCP; [$8 to $200 a month](https://cursor.com/pricing) | the article: answers 12.5 % more accurate with search by meaning; an A/B test: 0.3 % more of the code is kept, 2.6 % in large projects |
| [GitHub Copilot](https://docs.github.com/en/copilot/concepts/context/repository-indexing) | An index of the repository for search by meaning beside grep | none named | yes; [$10 to $100 a month](https://docs.github.com/en/copilot/get-started/plans) for a person | none found |
| [JetBrains Air Context](https://www.jetbrains.com/help/air/air-context.html) | Pieces of code (functions, classes) as embeddings, on its server or on the user's machine | none named | yes; part of the JetBrains AI subscription, the free one too | [announcement](https://blog.jetbrains.com/ai/2026/07/introducing-jetbrains-context-repository-intelligence-for-coding-agents/): 205 tasks of SWE-bench, 175 of an own repository, 1,953 of localization: up to 68 % fewer turns, up to 48 % cheaper |
| [Augment, Context Engine](https://www.augmentcode.com/product/context-engine) | Search by meaning over code, history of commits, documents, tickets | none named; "tribal knowledge" | [yes](https://docs.augmentcode.com/context-services/mcp/overview), local or hosted; tokens at list price plus 40 % | SWE-bench Pro, the same model: 32 % fewer tokens, 33 % less money, 1.9 points more solved |
| [Greptile](https://www.greptile.com/docs/how-greptile-works/graph-based-codebase-context.md) | A graph of functions, calls, imports for the review of pull requests | none; an [article](https://www.greptile.com/blog/semantic-codebase-search) of 2025: code is said in words before it is embedded, because that is found better | yes, for its comments and rules; [$1 a review](https://www.greptile.com/pricing) | one pair of examples in the article |
| [Qodo, Context Engine](https://docs.qodo.ai/developer-tools/context-engine-mcp) | Many repositories, an agent of its own answers | none named | yes; price **not verified** | none found |
| [Tessl](https://tessl.io/blog/tessl-launches-spec-driven-framework-and-registry/) | No index of the code: a specification is a file with a description, a list of capabilities and the interface | **yes, in words**: each capability with its test; `@describe` documents code that exists | yes ([its page](https://tessl.io/blog/how-tessls-products-pioneer-spec-driven-development/): "deterministic logic within our MCP tools"); the registry is open, the framework in closed beta (2025) | none found for navigation |

## Works on contracts and specifications

| work | what is written, by whom | what for | what Karkas takes or does otherwise |
|---|---|---|---|
| [Zaremski and Wing, 1997](https://www.cs.columbia.edu/~wing/publications/ZaremskiWing97.pdf) | conditions before and after a function, by people | finding a component in a library: exact match, *plug-in* match (it asks for less and gives more) and weaker ones, by a theorem prover | the levels `exact` and `plugin` are theirs in spirit. A closed vocabulary instead of logic: no prover, every comparison ends, a model can write it |
| [Graph → Contract → Code, 2026](https://arxiv.org/abs/2612.01657) | a graph of rules by people and a model; contracts of the modules computed from it, no tokens | writing code from rules, changing it by the difference of the contracts: 7,000 to 22,000 tokens against 126,000 for the whole source; on a second project only 3 times less and no more accurate | the same order (what is above is computed), but from code that exists. Its authors claim "addressability, not brevity": so do we |
| [Partial Contracts Suffice, 2026](https://arxiv.org/abs/2607.10291) | contracts by a model from the counterexamples of a checker | proving that a change keeps the behaviour; what the callers need is enough, a full description adds almost nothing | supports the split into what callers rely on and `kind=impl`. They prove, we do not |
| [Executable Code Knowledge, 2026](https://arxiv.org/abs/2608.16295) | contracts, evidence, relations beside chosen pieces of code, by the one who writes the code | impact of changed lines, tests to run, whether the knowledge is behind: hashes of the syntax told 50 real changes from 17 others without a mistake | the same way to know what is behind. It names itself a complement to search ("retrieval for coverage") |
| [Reversa, 2026](https://arxiv.org/abs/2605.18684) | specifications of old code by several agents, with links to the code, a confidence for each claim and the gaps left for people | moving old systems; one case, not finished | `doubt=`, `src=` and "nobody meets it" have the same purpose. It has no search |
| [SpecAgent, 2026](https://arxiv.org/abs/2610.05132) | conditions in ACSL for C, by a model | proofs with Frama-C: 604 of 811 targets | the way up if somebody wants proof instead of evidence |
| [SpecAgent, 2025](https://arxiv.org/abs/2510.17925) | another work of the same name: context prepared ahead for completion | speed of completion | the idea of paying when the index is made; no contracts |
| [ToolGate, 2026](https://arxiv.org/abs/2601.04688) | conditions before and after a call of a tool | letting an agent call it or not | not about code |
| [Better Specifications, Better Code, 2026](https://arxiv.org/abs/2610.25616) | contracts of a task by a fine-tuned model | writing single functions: 1.5 to 3.3 points more pass at the first try | a hint for stage 3: an own small model can learn to write them |
| [OpenSpec](https://github.com/Fission-AI/OpenSpec) with an agent that [mines specifications](https://github.com/affaan-m/ECC/blob/main/agents/spec-miner.md) | requirements and invariants in words, from code that exists, with links to tests | what a change is described against | words a person reads; no program compares them |

## Who already does what Karkas by guarantees does

Nobody was found, and the commercial products were looked at for exactly this. All of them index what the code **is** (names, calls, text, embeddings). Two describe what it is **for**, in free
words: RPG-Encoder for search, Tessl for people and agents to follow. Neither can say by a rule that one description answers another, that it is stronger or weaker, or who relied on a
description that is gone: a text is only similar to a text.

What the search did not find is not proof that it does not exist. The field moves fast: half of the works above are from the second half of 2026.

What is ours, then, is the joining and not the pieces:

1. guarantees in a small closed language, so that a program compares them and says how well they fit;
2. a formula for a small part, everything above it computed;
3. a hash under each guarantee: a change asks about the guarantees whose code changed and about those who relied on them, and stops there;
4. trust by evidence: a guarantee is worth what its tests notice.

What the others do better today: every language at once (codebase-memory-mcp, Serena), an answer seconds after a change without a model (all the graphs), search by meaning when nobody knows
the words (JetBrains, Augment, Copilot). Karkas pays a model before the first search; the graphs do not.

## Side G of the trial

**CodeGraph**, for these reasons:

- it runs on this computer without a key, has an MCP server, an MIT licence, and reads C and C++;
- it is the one others measured too, so our numbers can be compared: [936 runs on apache/superset](https://dev.to/neko1313_4/how-much-does-context-cost-an-ai-coding-agent-grep-vs-graph-vs-lsp-measured-across-936-runs-33m8)
  and [40 runs on Hono](https://dev.to/harrisonsec/i-tested-codegraph-on-hono-the-tool-call-savings-reproduce-the-cost-savings-dont-389p), both independent;
- in the first of them it was the most accurate on the hard questions (0.93; Serena 0.85, grep 0.71).

codebase-memory-mcp is the second choice. RPG-Encoder would be the most interesting opponent, because it too pays a model for the index, but it reads only Python.

What `trial.json` needs for it (from its README, tried by nobody here yet):

```json
{"name": "G", "mcp": "codegraph.json", "prepare": "codegraph init . --yes --local-only"}
```

`codegraph.json`:

```json
{"mcpServers": {"codegraph": {"command": "codegraph", "args": ["serve", "--mcp", "--no-telemetry"], "alwaysLoad": true}}}
```

It counts how it is used and sends the sums home unless told not to: `--no-telemetry` for the server, `CODEGRAPH_TELEMETRY=0` for `init`. Install the program for the trial only, and do not run
`codegraph install`: that writes into the settings of every agent on the computer, also those of side A.

## What their measurements say for ours

1. **The answer depends on the question.** 936 runs: where something is defined, all four ways are equally right and an index is three times cheaper; what a change reaches, grep is right in 0.71
   and costs 6 to 24 times more. So the tasks of the trial are real commits of three kinds (`add`, `change`, `repair`), and the report shows each kind.
2. **Fewer calls are not less money.** On Hono (280 files) CodeGraph saved 55 % of the calls and cost 6.8 % more: what an index answers stays in the window and is read again every turn. So
   the trial counts every token, also those of the cache, and money.
3. **An index can cost quality.** codebase-memory-mcp says it openly: 83 % against 92 %. So "K solves no fewer tasks than A" (H3) decides beside the tokens.
4. **The side without the tool finds the tool.** In 26 of 28 runs of CodeGraph's own measurement the agent that should have worked without it found the program and used it through the
   shell. So the trial does not count a run in which a side started the program of another side.
