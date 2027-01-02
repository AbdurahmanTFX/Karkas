# Karkas benchmarks (section 17)

    karkas bench run --scenario s1|s2|s3 --method A|B|C --model <name> --reps 5 [--auth api|subscription]
    karkas bench report

- A — Claude Code alone (`claude -p ... --output-format json --bare`), no Karkas files.
- B — Claude Code + Karkas: the MCP server, the guide (CLAUDE.md), the subagents of the model
  tiers (`--agents`); `karkas init` in S1; the agent approves its own proposals and each approval
  counts as an intervention (docs/adr/0014).
- C — the full Karkas pipeline (architect, orchestrator, navigators, workers, testers).

Data: `wavkit/spec.md` (the task description, exact CLI and formats), `wavkit/s2_tasks.txt`
(five extensions), `wavkit/bugs/*.json` (five injected bugs for S3, applied to the
reference project `tests/fixtures/wavkit`). Results: `results/<date>/<scenario>-<method>-<n>.json`;
`karkas bench report` writes `results/report.csv`, `results/report.txt`, `results/report.html`.

Hidden acceptance tests live OUTSIDE this repository (17.6). `[bench] hidden_tests` in
karkas.toml points to a folder with `run.py`; `wavkit/hidden_tests.example/` shows the format —
copy it elsewhere, extend it, and delete the copy from the working tree before measuring.

Every run uses a fresh copy, a unique marker at the start of every prompt (no prompt cache
across runs), the same budget and models; approvals in method C count as human interventions.
By default A and B use an API key (ANTHROPIC_API_KEY, `claude --bare`). `--auth subscription`
runs them on the claude.ai login instead (the key is removed from Claude Code's environment, the
user's own settings, skills and MCP servers are left out); those costs are estimates and the
report lists them apart. Method C with `--auth subscription` runs in mode mcp with `launch = "claude"`
(ADR 0029): Karkas serves its agents' turns with one headless Claude Code per run on the login, and the
cost is those sessions' own estimate (.karkas/mcp/launch/costs.jsonl); with `--auth api` it needs an API key.

Every Claude Code session (methods A/B) runs with `--output-format stream-json --verbose`; its whole
stream is saved next to the result (`<scenario>-<method>-<rep>.p<N>.jsonl`). The result records
tokens per model (subagents included) and tool calls by name; `karkas bench report` lists, per
group, the subagent calls, the Karkas tool calls and the models that actually worked. Agents'
builds get `KARKAS_DOCTEST_DIR` (generated CMakeLists honour it), so no method downloads doctest.

## `karkas trial`: does finding places by guarantees pay? (docs/adr/0095)

`karkas bench` compares whole methods on one small program. `karkas trial` takes real commits of a repository and
measures the search by formulas on them, in an order that leaves no room to bend the result afterwards: what is
measured, and from which numbers on it counts as reached, is written down and closed by sums (`*.sha256`) before
anybody has seen a task.

    mkdir trial-of-x && cd trial-of-x        # outside of Karkas and of the repository
    karkas trial announce --name x --repository ~/src/x --base <commit> --last <commit> \
        --check "cmake -B build && cmake --build build -j4 && ctest --test-dir build" --sides A,K,K1
    karkas trial state                       # what is closed, and what comes next

| step | what it does | closed by | costs |
|---|---|---|---|
| `announce` | `trial.json` (sides, model, thresholds, limits), `PREREG.md`, the prompts | `freeze prereg` | |
| `base`, then `karkas import` and `karkas spec mark` in `base/`, `cards` | the cards and formulas of the repository at the base commit, with what they cost | `freeze cards` | the marking: `karkas spec mark --dry-run` says how much |
| `tasks`, `check`, `known` | the tasks by the announced rule, every commit left out with its reason; is the hidden check red before and green after; does the model know the repository by heart | `freeze selection` | `known` |
| `formulas` | the tasks in the words of the project; the translator sees neither code nor cards | `freeze formulas` | yes |
| `search` | every announced profile of the search over them, no model | | |
| `causes` | of the bugs: a model reads the first places found and names the cause | | yes |
| `estimate`, `run --rehearsal`, `run` | every task by every side, in a copy at the parent of its commit; the tests of that commit judge the change | | yes, most of it |
| `report` | `REPORT.md`: each threshold reached, missed or not measured, and what the numbers do not say | | |

Sides: **A** Claude Code alone; **B** with the MCP server and the guide of Karkas; **G** with another index of the code
(its servers and the command that builds it are given in `trial.json`); **K** an orchestrator that sees guarantees and
no code, with one worker a block; **K1** one agent that may search the guarantees.

- Nothing is paid without `--allow-usd N`, and nothing starts that could go past that sum. What is there already is
  not asked or run again, so a stopped trial goes on where it was.
- A closed file that changed stops the runs. `karkas trial deviate <stage> "why"` writes the reason into
  `DEVIATIONS.md`, closes the stage again, and the report names it.
- A run that ended at its own limit of money or time counts as not solved. One that the service cut off, or whose MCP
  server did not start, counts as no run and stops the trial.
- The copies lie in the temporary folder of the system. Where that is in memory give `--work <folder>`, but not one
  inside of the trial: the tasks would lie beside the copy.

## Comparing with clangd

`clangd/compare.py` shows where the reader of C and C++ and clangd differ on the same files: functions, types and calls, with a count for each kind of difference. It is a tool for the work on
the reader. It is no part of Karkas, and no build and no test calls it (docs/adr/0133).

    python3 bench/clangd/compare.py --karkas build/dev/src/apps/cli/karkas <project>
    python3 bench/clangd/compare.py --karkas build/dev/src/apps/cli/karkas --header /usr/include/boost/container/string.hpp

A "lost" line is a fault of Karkas until somebody has looked at it: it becomes a ticket. "only here" is most often something clangd cannot show: a macro, a cast, a branch this configuration
switches off, an object that is built.
