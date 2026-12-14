# 0063 — The graph of tickets: needs, parent, ready tickets, what runs together

Status: accepted (branch nightly)

## Context

Tickets were independent: nothing said "this one waits for that one", there was no list of what can start,
and nothing told which tickets may run at the same time. A team (one organizer, several block owners) and
the agents both need that order. Research on agent teams (LATTE, LLMCompiler, Beads) shows that a shared
graph of tasks with statuses saves tokens and time; Karkas already has Kahn and Tarjan (ADR 0058).

## Decision

- **Ticket lines** `needs T-NNNN` (repeatable) and `parent T-NNNN` in the ticket's header. They are links,
  not history: `TicketStore::set_links` replaces them (every ticket named must exist, and no cycle).
- **Running**: `karkas ticket run` (and the engine behind every client) refuses a ticket whose needs are not
  all closed, naming them; `--force` runs it anyway.
- **The graph** (`core::ticket_graph`): ready tickets (status open, needs closed), batches of ready tickets that
  share no block (a ticket's block is its scope or the block it is about; none = conflicts with all; greedy, in
  id order), who waits for whom, cycles (strong components), the longest chain.
- **Commands**: `karkas ticket add <feature|bug> "<text>" [--scope B] [--needs T]... [--parent T]` creates a
  ticket without running it; `karkas ticket link <T> [--needs T]... [--parent T]`; `karkas ticket ready`.
  MCP `kk_ready` returns the same text, so a coordinating client starts each batch with `kk_ticket_run`.

Later: the GUI's ticket panel shows the needs; the organizer hands ready tickets to block owners (team mode).

## Consequences

- Planned work runs in order; independent work can run side by side.
