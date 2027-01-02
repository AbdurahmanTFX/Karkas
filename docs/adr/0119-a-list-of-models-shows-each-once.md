# 0119 — A list of models shows each of them once, and says in words what it chooses

Status: accepted, 2026-12-26 (C-0109; widens points 2 and 6 of ADR 0109)

## Context

A project has three AIs from the start: `strong`, `medium` and `cheap`. Since ADR 0109 every list of AIs in the window showed the other models of an AI under it. The three have one key, so the same four models of Claude stood there three times, under names out of
`karkas.toml` with "(MCP)" behind them and the ids of the API: fifteen lines for four models. Beside it stood a second field with the words "as the AI has it" and "low", "medium", "high"; nothing said what of. The user did not understand what it is for.

## Decision

1. **The models of one connection are one group, each model once.** AIs of the project with the same service, address, key and client differ in their model alone, so they are lines of one list. `AiLink::choices()` makes it, and every list of the window uses it: "Who works where", the toolbar of the schema and
   "Model" in the menu of the chat.
2. **The names are the ones people use**: "Opus 5.5" for `claude-opus-5-5`. At the right end of a line stands what the project has the model for: small, medium and large tasks for `cheap`, `medium` and `strong`, which is where "auto, by size of the task" sends an agent; the name of the AI for any other.
3. **The name of a connection stands over its models only where there is more than one**, or where something is wrong with it ("not connected").
4. **What is written to `karkas.toml` does not change**: `strong` for a model an AI of the project has, `cheap:claude-fable-5-1` for another one of that connection. A place that says `strong:claude-sonnet-5-5` is shown as Sonnet 5.5, the same line as `medium`. Two AIs with one model and a different effort stay two lines.
5. **How much a model thinks** has the name of its column over it, and the open list starts with a sentence that says what it is: how long the model thinks before it answers, and what more of it costs. Nothing chosen is "as usual", with the level when the AI has one of its own.

## Consequences

- The word "strong" is still in `karkas.toml`, on the page of the connections and in `karkas mode`; the lists no longer need it.
- An AI of the project with a model Karkas has no list for is a group of one line.
