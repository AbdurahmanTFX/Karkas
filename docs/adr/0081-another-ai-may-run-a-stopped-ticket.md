# ADR 0081: another AI may run a ticket that stopped on a human

Status: accepted (2026-12-18). Amends ADR 0020.

## Context
ADR 0020 refuses to run again a ticket whose last run stopped on something only a human resolves
(escalated, needs_contract_change, needs_tester) while nothing changed since. "Nothing changed" was a
fingerprint of the cards, every api/ and the frozen set. Found on a game made through MCP clients: the human
connected Antigravity instead of opencode and pressed Continue on the tickets of the old client; they were
refused ("nothing changed since"), and the GUI had no way past it (`--force` is a CLI flag).

## Decision
- The fingerprint (`state_hash`) also holds the AI of the agents: the mode and client, the model of each
  role, level and block, and what each model is (provider, model, server, client). Another AI is a change:
  the ticket runs. Tickets stopped before this version have a fingerprint without it: they may run once.
- The GUI says when the last agent of a ticket ran on a model the agents no longer go to (`gui::ai_changed`:
  the `model=` of its trail is gone from karkas.toml, or no role, level or block names it and no role in
  `auto` could pick it in this mode). The ticket card and its answer in the chat show "This ticket was worked
  on by another AI (x); the agents now go to y." and the button "Continue with the new AI".
- A refusal in the chat has "Run anyway", which runs `/ticket run <id> --force`.

## Consequences
- Tests: engine "a ticket that stopped on a human runs again once the AI is another one"; chat "a ticket worked
  on by an AI the agents no longer go to".
- A change of models that are not used by any role also counts as a change (one run more, never one less).
