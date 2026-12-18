# 0090 — What a client spent, and a page that runs

Status: accepted, 2026-12-19 (amends 0031, 0037, 0076, 0079, 0086)

## Context

The first game made by Karkas's agents on Antigravity (pig_wash: HTML, CSS, JavaScript; 18 runs). Its own reports and the user
named these:

1. **Nothing was counted.** The Costs tab showed `$0.0000` for 2.4M tokens. Only Claude Code's sessions had a row in costs.jsonl;
   a run of any other client kept the estimate of its turns, and a provider `mcp` without a price cost 0.
2. **The estimate was wrong for long answers.** ADR 0031 took the output for five times the answer, fitted on answers of a few
   hundred characters. A worker that wrote a file of 44,500 characters had "used" 63,000 tokens: the run of `renderer` ended on its
   budget of 150,000 with its work done and not reported.
3. **The page could not be started.** `karkas run` said "open blocks/app/index.html in a browser"; named as the program, sh
   answered "Permission denied" (exit code 126).
4. **Antigravity served another project.** It reads only `~/.gemini/config/mcp_config.json`, which holds one `karkas`: the first
   session asked the server of Test_game for the turns of pig_wash.
5. **Four runs of one worker ended on empty answers.** Before a long edit Gemini wrote "let me send the edits" with `calls: []`, got one
   reminder, and did it again.
6. `karkas test` listed two passed tests of 49 (the words "errors" and "passed" in their names) and left the counts out.

## Decision

1. **The session of Antigravity reports its tokens.** It starts with `--output-format json`; `RunLauncher::agy_result` reads its
   result as one of Claude Code (input without the cache, output with the thinking, cache reads). The money: the price of
   `[prices]` (by the model, or by the client's name as the list of runs has it: "Antigravity"), else the vendor's list price (`llm::list_price`) of the model Antigravity is set to (`llm::client_model`, its
   settings.json). It is what the tokens would cost through the API, not what the subscription takes. No price known: the row
   has no `cost_usd`.
2. **No price is not "free".** `metrics::unpriced`: `karkas cost` counts such runs and prints the line for `[prices]`; the Costs
   tab shows tokens beside money and says how many runs have no price; the list of runs shows a dash.
3. **The estimate of a turn's output is 260 tokens + 0.515 per character of the answer**, fitted on 81 sessions of Claude Code
   (answers of 186 to 18,857 characters a run): mean error 17%, it was 38%, and the total 0.98 of the real one, it was 1.59.
4. **`karkas run` opens a page** with the browser of the desktop (`core::open_with_desktop`, detached: Stop and the end of karkas-gui do
   not close the browser), by itself and when `run_command` is only the name of a page. The entry file of a language with an
   interpreter (Python, JavaScript, shell, Ruby, Lua, PHP, Perl) runs with it: `main`, `app`, `index`, ... or the only file
   (`agents::entry_script`). Of several built programs the one named like the project is taken (ADR 0079 took only a single one).
5. **The environment of a session names its project** (`KARKAS_SERVE_PROJECT`, `KARKAS_SERVE_CLIENT`): a `karkas mcp` with them serves that
   project and only the agents' turns, whatever project its arguments name. Antigravity hands its environment to the servers it starts
   (checked with agy 1.6.0). Its session now has the two tools the prompt allows, not all of karkas.
6. **An MCP client gets four reminders in a row**, each asks for exactly one small call; an answer with a call begins the count anew.
7. **node --test**: the counts are kept, passed tests are not listed.
8. A worker whose run ends on a limit says so in the summary. The architect is told the limit of `purpose` (W04) and to name in a
   card the keys of data a third block hands over; the composer is told that the stylesheet comes after it, as ADR 0086 wants it.

## Consequences

- Runs made before this have no row of their session: their tokens stay the estimate, without money.
- Codex, Gemini CLI, Qwen Code, OpenCode and custom commands keep the estimate; a price in `[prices]` gives them money.
- The list prices of Gemini 4 were read on 2026-12-19; from 2027-01-12 Google also bills cache writes, which Antigravity does not report.
- The keys of handed-over data are asked of the architect in words; nothing checks them yet.
