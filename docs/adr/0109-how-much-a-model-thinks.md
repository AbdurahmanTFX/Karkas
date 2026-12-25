# 0109 — How much a model thinks, and which model of an AI works, is chosen in the window and reaches every client

Status: accepted, 2026-12-26 (widens `[effort]` of ADR 0020)

## Context

The effort of a model could be set by hand in `karkas.toml` alone, for a tier and for a role, and it reached only the models Karkas calls itself. Agents served by Claude Code, Codex or Antigravity ran with whatever the client does by itself.
The user asked to choose it in the window, for a role, a level and a block as an AI is chosen, and for the task at hand. Then the same for the model: with one subscription one has Haiku, Sonnet and Opus, but an AI of the project was one model,
and a second one needed a second entry written by hand.

## Decision

1. **Four places, the closest wins**: the task (`[effort] task`), the block with everything inside it (`[effort.blocks]`), its level (`[effort.levels]`, for the roles that decide, as `[levels]`), the role (`[effort] <role>`), and last the AI itself
   (`effort` of `[models.<name>]`). `Config::effort` is the one place that decides. An effort does not depend on the AI: a block can think more without another AI.
2. **The window**: a field in the form of an AI, a second choice beside each AI on the page "Who works where", and "How much they think" in the menu of the chat. The last one is for the task at hand: it stands in the project until it is switched
   off, and a chip beside the message says so, as with the tester and the designer (ADR 0093).
3. **A turn carries it to its client** (`McpTurn::effort`), and the session is started with it: `--effort` for Claude Code and Antigravity, `-c model_reasoning_effort` for Codex, `{effort}` in a command of one's own. The generated subagents of
   Claude Code get the effort of their AI. Gemini CLI, Qwen Code, OpenCode and the editors have no such option: the window says so and offers none.
4. **A client is never started with a level it does not know**: it would not start at all. The level is left out then, the model does as it does by itself. `client_effort_levels` holds what each client takes.
5. Antigravity has the effort in the names of its models as well. The form asks the client for its models (`agy models`, `opencode models`) and offers them; no model runs for that.
6. **A place names an AI or one of its models**: `claude:sonnet` is the AI `claude` running `sonnet`. It stands wherever an AI may stand (`[routing]`, its levels, blocks and tester, and the same under `[mcp.routing]`), and takes everything else
   from that AI: its key, its limits, its price where it is known. Each list of AIs in the window shows the models under theirs; no new entry in `[models]` is needed.
7. **The task at hand has its own AI** (`[routing] task`), before every other place, as with the effort: "Model" in the menu of the chat, a chip says that it is on.
8. **What models there are** says the catalogue for the APIs and a client that lists them (`agy`, `opencode`), asked in the form and kept on this computer. For Claude Code, Codex and Gemini the short list stands in the program, and a name can be typed.

## Consequences

- The levels differ between the APIs. One that a server does not know comes back as the error of that server; Karkas does not translate one level into another.
- A session serves one run, so the effort of a run does not change while it goes on.
