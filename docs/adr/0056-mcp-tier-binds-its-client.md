# 0056 — An MCP tier's turns go to its own client; health of the tiers in use

Status: accepted (extends ADR 0024, ADR 0029, ADR 0055)

## Context

ADR 0055 let a level, block or role use an MCP tier (`[models.mcp_agy] provider = "mcp", client = "agy"`) next to
API tiers. A review found that the choice did not hold:

- The tier's `client` was cosmetic: every `karkas mcp` took the oldest waiting turn, so with Antigravity on level 1
  and Claude Code on level 2 whichever client polled first served both, and the turn even said "(any MCP client)".
- `connect_mcp_client` and the GUI wrote the client's display name as the tier's `model` ("Antigravity",
  "Claude Code"); `[agents] launch = "claude"` then started `claude -p --model "Claude Code"`. An MCP tier bound to
  Claude Code was also told to use a subagent `karkas-mcp-claude` that is never generated.
- Mode api with MCP tiers: the MCP instructions and `kk_task` said "the agents work through the API", so the client
  was never told that some runs wait for it.
- The health check passed when any one tier worked. A project with only a tier added by "+ Add" (`deepseek`) was
  "Ready", though the roles and the workers' routing use `strong` / `medium` / `cheap` and every run failed with
  "no [models.strong]". An MCP tier whose client had no karkas entry was "Ready" too.
- Goose was "connected" whenever Claude Code's `.mcp.json` had karkas, and connecting it wrote `.mcp.json`, which
  Goose does not read. The global configs (Antigravity, Windsurf) hold one karkas entry; connecting a second project
  silently took it from the first.

## Decision

- **Binding.** `ModelTier::bound_client()` is the `client` of an MCP tier other than `""`, `"any"`, `"generic"`. The
  agent loop puts it into the turn's meta (`McpTurn::client`); the MCP queue keeps it.
- **Who a server serves.** `karkas mcp --client <id>` names it; without the flag the client's `initialize`
  (`clientInfo.name`, mapped by `llm::mcp_client_from_info`: "claude-code" → claude, "cursor-vscode" → cursor, ...)
  does. `connect_mcp_client` writes `--client <id>` into every config read by one client only; the shared `.mcp.json`
  (Claude Code, any client) gets none.
- **Serving.** `McpTurns` takes a bound turn only on its client's server: other servers skip it, and asked for it by
  run they get "Run X is for Antigravity: leave it to that client"; the list marks it "not yours". A server whose
  client is unknown serves every turn, as before (backward compatible). A launcher serves only unbound turns and its
  own client's (claude / codex / gemini; a custom command serves all) and names its client in its `--only-agent`
  server.
- **Model of an MCP tier.** Optional: the model the client is asked to run (the headless launch passes it, none →
  the client's default). `llm::mcp_tier_model` treats a display name written by ADR 0055 as no model; runs are
  journaled under `llm::tier_display_model` (the client's name). MCP tiers get no Claude Code subagent.
- **Mode api with MCP tiers.** The MCP instructions, `kk_task`, `kk_implement` and `kk_prototype` name the MCP tiers
  in use and tell the client to serve the runs meant for it.
- **Health of the tiers in use.** `check_ai_health` collects the tiers of `[roles]` (a worker on "auto" →
  cheap / medium / strong; roles without an entry → their defaults), `[levels]`, `[blocks]` and the escalation chain,
  and reports, most serious first: no models, a missing key, an unreachable local server, a used tier without
  `[models.<tier>]`, an MCP tier whose client has no karkas entry for this project (mode mcp without a launcher: no
  client at all). Every problem is in `AiHealth::issues`; the GUI shows them under "By levels & blocks" and in the
  status bar, `karkas ai` prints them. Mode mcp with client "any" ignores undefined tiers (they are hints).
- **Discovery.** One catalog of MCP clients (`llm::mcp_client_kinds`) for discovery, connection, the GUI and the CLI.
  Goose: its own `~/.config/goose/config.yaml` decides "connected"; connecting it writes nothing and names the
  `goose configure` steps. A global config's entry counts as connected only when it serves this project; replacing
  another project's entry is said in the result.
- **GUI.** The MCP form asks for the client and an optional model (no display name as a model) and says where its
  turns go; the tier list and the combos show the client and "not connected"; in mode mcp an API tier is shown as
  `[API→MCP]`. The schema toolbar again has a compact chip for the AI of the current level or the selected block (it
  writes the same `[levels]` / `[blocks]` as Settings -> AI).
- **CLI.** `karkas ai` lists the problems and the connected AIs, suggests only clients not yet connected;
  `karkas ai connect <client> --keep-mode` only adds the MCP tier.

## Consequences

- Existing registrations without `--client` keep working: the client is taken from `initialize`, or stays unknown
  and serves every turn. Running `karkas ai connect <client>` again writes the flag.
- A turn bound to a client that is not running waits for it and ends with a message that names the client, instead of
  being answered by another client.
