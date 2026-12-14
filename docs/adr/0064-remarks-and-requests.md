# 0064 — Remarks and requests: messages between people about blocks

Status: accepted (branch nightly)

## Context

Pins (ADR 0059) speak to the AI. People who share a project also need to speak to each other about a block
without the AI reading it: an organizer notices something in a block ("allocations on every frame"), the
owner of one block needs something from another ("mix needs the length of the echo tail"). Until now that
lived outside Karkas or became a ticket at once.

## Decision

- **Remark** `.karkas/remarks/R-NNNN.ksl`: `block`, optional `at file:line`, `by`, `created`, `status`
  (open | resolved | dismissed), `text`, and a `--- thread` of `re YYYY-MM-DD who: text` lines. The owner
  answers, resolves or dismisses it, or turns it into a **pin** of the block or a **ticket** limited to the
  block (the remark is resolved with a line naming what it became).
- **Request** `.karkas/requests/Q-NNNN.ksl`: `from` and `to` blocks, `by`, `kind` (behaviour | contract |
  question), `status` (pending | accepted | rejected | done), `text`, a `--- sketch` of KSL diff lines for a
  contract, a thread, and a `--- result` naming what accepting it made. Accepting: behaviour → a feature
  ticket limited to the `to` block; contract → a pending change `C-NNNN` of the `to` block from the sketch;
  a question is answered instead (and is done). An accepted request becomes done when its ticket is closed and
  its change approved (checked when a ticket closes and when requests are listed).
- **Never in the AI's context**: agents get pins, not remarks or requests; an accepted request reaches the AI
  only as the ticket or change it made (test in `economy_test`).
- **Checks**: E12 a remark or request file that does not parse; W12 one that names a block the schema does
  not have.
- **CLI** `karkas remark add|list|reply|resolve|dismiss|reopen|pin|ticket`, `karkas request
  add|list|accept|reject|answer`. **GUI**: a mark on blocks with open remarks or pending requests, and a
  "Remarks and requests" section in the inspector (answer, resolve, dismiss, to pin, to ticket; accept,
  refuse, answer; leave a remark, send a request).
- The KSL records `@remark R-NNNN` / `@request Q-NNNN` now accept those ids (the parser allowed only T- and
  C- before).

Later: the mark at the line of `at` in the code editor; in team mode, a worker's `needs_contract_change`
about a neighbour offered as a request to that neighbour's owner.
