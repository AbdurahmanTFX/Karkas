# 0072 — A request for several selected blocks, and for an agent named by the human

Status: accepted (amends ADR 0034, 0035, 0036; spec 10.2, 13.2, 13.3)

## Context

ADR 0034 limited a request to one block. The author asked for two things in the chat: to select any number of
blocks, also of different levels, with every agent working only within them; and to call one agent by name
(`/tester`, `/worker`), the request reaching it directly "but always through the orchestrator".

## Decision

### Several blocks

- The ticket's `scope` holds block ids separated by commas: `scope stream.ring, dsp`. Each stands for itself and
  everything inside it. `core::checked_scope` refuses an unknown block before a ticket exists, drops repeats and
  blocks that lie inside another one of the list. Old tickets read as before.
- `--block` of `karkas task` and `karkas debug` (and `--scope` of `karkas ticket add`) may be repeated or hold a
  comma list; so does `block` of kk_task and kk_debug.
- One block: the first run starts at it, as before. Several: the orchestrator decides first. It gets the selected
  blocks with their kinds and purposes and the links between them, found by the program.
- **The limit is kept by the program, not by the prompt.** `dispatch`, `next` and a climb out of a group were
  checked already. New: a change that touches the card of a block outside the scope is refused, from the
  orchestrator, a worker or the architect, in Auto too. ADR 0034 left changes free, because a link may need the
  card of an outside block. Now the agent escalates and names what must change there, and the human selects that
  block as well.
- Every agent's path view shows the scope line and says what it means, so a worker names what is missing outside
  instead of working around it.
- A prototype drawn inside a group limits its task to the group and to the outside blocks it draws a dependency
  from: their cards have to change.
- Tickets whose scopes share a block do not run side by side (`ticket_graph`).

### An agent by name

- Ticket field `agent worker|tester|architect`; `--agent` of `karkas task`, `debug` and `ticket run`; `agent` of
  kk_task, kk_debug and kk_ticket_run.
- The orchestrator always decides first, also with one block selected. It picks the block and says in `why` what
  the request means there. The program refuses a block where the named agent has no work: a group for the worker,
  the entry block for the tester, an imported block for the architect.
- The agent then takes the request itself:
  - worker: as in any ticket, without a navigator on the way;
  - tester: contract tests of a leaf, integration tests of a group, a behaviour test of an imported block. It
    changes no code. When its tests fail, the ticket waits for the human, who may give it to the worker;
  - architect: the cards and api/ inside the block. A frozen api/ becomes a change that waits for approval.
- The ticket closes when the agent (and the blocks planned in `next`) are done, without one more decision.
- A message names its agent or none: `ticket run --note` without `--agent` goes the usual way again. A run without
  a message (after Stop, after an approval) keeps the agent.
- Only these three produce something on their own. Navigators only pass a ticket on, and a question to a block is
  `karkas ask`.

## Consequences

- One more orchestrator call for a named agent on a single selected block; one call less at the end.
- Tests: `scope_test.cpp` (several blocks, refusals, each named agent, the next message), `tickets_test.cpp`,
  `prototype_test.cpp`, `mcp_test.cpp`.
