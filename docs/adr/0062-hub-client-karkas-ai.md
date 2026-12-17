# 0062 — Karkas Hub client and the Karkas AI provider

Status: accepted (branch nightly)

## Context

Karkas AI is a schema AI offered as a service (Karkas Hub, a separate closed project): it answers the turns
of the schema roles (architect, orchestrator, navigators, adapt) so that a user's own AI and its limits go to
the code only. The open client needs a way to log in, to send those turns, and to show the state — and must
keep working without any Hub.

## Decision

- **Provider `karkas_ai`** (`kk/llm/hub.hpp`, `HubProvider`): a tier `[models.karkas] provider = "karkas_ai"`
  sends each turn to `POST <hub>/v1/ai/turn` — system, tools and messages as the MCP bridge writes a turn,
  plus role, block, ticket and run. The agent loop, its tools, sandbox and journals stay in the client.
  `429` (fair use) and `5xx` are retried with `retry-after`; `401/402/403/409/413` give a message that says
  what to do. Its runs cost nothing per token in `karkas cost` (a subscription).
- **Login** by OAuth device code (RFC 8628): `karkas login [--hub <url>]` shows a code to confirm in the
  browser and saves the token in `~/.config/karkas/credentials.json` with owner-only permissions (or
  `KARKAS_TOKEN` for CI); `karkas logout`, `karkas account`. `[hub] url` lives in the user's configuration.
  There is no built-in Hub address yet: the service and its name are not decided.
- **Health**: a used tier on Karkas AI without a login or Hub address is `HubLogin` (status bar, Settings,
  `karkas ai`).
- **GUI**: Settings -> AI -> Connections starts with a Karkas AI card: log in (code and address shown while it
  waits), log out, and "Schema by Karkas AI, code by my AI", which writes `[models.karkas]` and gives it the
  roles architect, orchestrator, navigator and adapt.
- **Protocol**: `docs/hub-protocol.md` (the client side only).
- No new module: the client lives in `libs/llm` next to the other model clients; the team features will need
  their own block (a schema change for the user to approve).

## Update (2026-12-15): not available yet, test Hub

- Until the Hub opens to everyone, Karkas AI is shown as **not available yet**: without `[hub] url` the
  Settings card says so and the switch is off, `make_provider`, `karkas login` and the health check name the
  way out (the schema roles stay with the user's own AI; a test Hub: `karkas login --hub <url>`).
- The client keeps blocks it does not know (thinking) and sends them back unchanged; a long turn may start
  with keep-alive spaces and carry a late error in a 200 body; an ended access token is refreshed once.

## Consequences

- Without a Hub nothing changes. With one, a project moves its schema roles to Karkas AI with one switch.
