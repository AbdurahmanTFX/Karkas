# 0091 — Names that meet, runs left half done, what every client spent

Status: accepted, 2026-12-19 (amends 0037, 0086, 0090)

## Context

What ADR 0090 left open of pig_wash (HTML, CSS, JavaScript; Antigravity):

1. `hud` read `strings.mute_label`, `pig_data.strings()` returned `mute_on`; `tool.icon` against `icon_svg`; `metrics.clean` against `clean_pct`.
   Six such places, 49 green tests: each block was tested with data its own agent had made up. The two blocks have no link (the page passes
   the data on), so neither agent saw the other's card, and JavaScript has no type that would not compile.
2. A block whose run ended on its budget was `implemented`: it had a file.
3. Gemini CLI, Qwen Code, Codex and OpenCode were still counted by the length of their answers.

## Decision

1. **Data that is handed on is found from the cards** (`core::handed_data`): a parameter named like a function of a third block that returns
   data (`texts` <- `content:texts`, `mask` <- `pig_data:pig_mask`, `state` <- `wash_state:create`), when some block uses both. Only for
   languages without declared types (`core::shapes_on_cards`: JavaScript, Python, Ruby, Lua, PHP ...), outside C/C++.
   - Its worker gets the notes of the maker and may read its files; the maker's worker is told who reads its data.
   - `implement` writes the maker first (`written_before`).
   - **W14**: no note names the keys of such data. The architect hears it once at its report.
   - **D12**: a block reads a key that neither the card nor the code of the maker gives, nor the block between them. Read by words of the
     code, not by a type checker: an alias, a destructuring, an item of a list and `d.get("key")` are followed; of several names tried for
     one value (`t.key || t.hotkey`) one has to fit. A hint (W), never an error. The worker hears what its own run added once at its report, then the
     entry block's agent; what is left stands in the result of `implement`.
2. **A run that ended before its report leaves a mark**: `.karkas/approvals.json`, needs_review with `unfinished: <why>`, when it had changed files. The
   inspector and `karkas status <block>` show it, `implement` takes the block again, a finished run or the end of the ticket clears it.
3. **Every client's session reports its own count**: Gemini CLI and Qwen Code with `--output-format stream-json`, Codex with `exec --json`, OpenCode with
   `run --format json` (`RunLauncher::session_result`). Money: what the client names, else `[prices]`, else the list price of its model.
4. `karkas test` outside C/C++ names the test files by block, or those of the block asked for, and where a failed test stands.

## Consequences

- D12 on the first versions of pig_wash: it names every one of the six but `rx`/`ry` (read through a helper, `firstNumber(spot, ["r", "radius"])`). On the four
  other projects at hand: none named, none known to be missing.
- D12 also names spare names a careful agent tries (`preset.blobs`, `preset.patches`): they show that it did not know the data.
- Client versions without these options fail at the start of a session; the message of the client is shown. Codex, Gemini CLI and Qwen Code were checked
  against their published code and samples of their output, not with an account; OpenCode and Antigravity were run.
