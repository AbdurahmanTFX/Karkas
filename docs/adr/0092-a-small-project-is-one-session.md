# 0092 — A small project is one session's work

Status: accepted, 2026-12-19 (amends 0037, 0085, 0086)

## Context

Karkas gives every block its own agent, so that a large project fits into small contexts and several models. The user measured what that costs a
small one: pig_wash (8 blocks, 144 KB of JavaScript) took 13 minutes block by block and 4 in one session; a feature across four blocks 10.8 minutes
(orchestrator, four workers, a tester) against 1.5. The pieces did not fit either (ADR 0091): each agent saw its own block, and 58 green tests ran
every block with stand-ins of the others.

## Decision

1. **One agent for a small project** (role `builder`, `templates/prompts/builder.txt`): outside C/C++, up to `[limits] one_session_blocks` blocks (12; 0 = never) and
   200 KB of code. It works in the sandbox of the repair agent (`Sandbox::project_wide`): the files of every block, no cards, no tests/contract/.
   - `karkas implement all`: one session writes all blocks. What it leaves unwritten goes to an agent per block, as before.
   - A ticket: no orchestrator and no tester. A change of the cards is proposed for all blocks at once and goes the usual way (a human, or Auto). What the
     agent cannot do goes to the orchestrator with what it said. A session that ended on a limit is followed by another one that goes on.
2. **A plan of several blocks in a larger project** goes to one such agent too, limited to the blocks of the plan, when these are few and small enough.
3. The checks stay the program's: the project is built and tested before and after, the drift checks run, the ticket closes only when the whole project is
   in order, the cards get their history.
4. **A test of the whole.** Who puts a new program together (the builder in `implement`, else the agent of the entry block) is refused its report once while no test names
   the files of most blocks the entry block calls, or its page (`agents::no_whole_test`).
5. An agent per block stays where that was chosen: C/C++ (a contract in api/ frozen before the code), blocks with different models, a block with a tool of its own, team mode,
   a ticket limited to one block or given to a named agent.

## What was not taken from the same advice

- **W04 (a purpose over 100 characters) stays**, but the architect hears it with the card it has just written, so new cards do not collect it.
- **Auto stays off by default**: that cards change only with the human's word is the point of them. It is one switch (`[agents] auto_approve`).
- **One warm session for all runs** of a client: a session that served one run carries its text into the next; with one session for a small project there
  is nothing to warm up.

## Consequences

- Measured on one project (a memory game, 7 blocks, 38 KB, Antigravity with Gemini Helium, the same cards; list prices):

  | work | one session | an agent per block |
  |---|---|---|
  | write it (`implement all`) | 319 s, 1 session, $0.90 | 389 s, 7 sessions, $1.28 |
  | a feature across six blocks | 132 s, 1 session, $0.35 | 777 s, 14 sessions, $2.16 |

  One run each, so the direction counts and not the digits. Both games were played to the end in a browser; only the one session wrote a test of the whole by itself.
- The feature block by block showed a fault of its own, corrected here: the test of the whole in the entry block failed until the last block was done, and each worker before
  it was taken for failed and sent again. `agents::failed_tests_by_block` reads from the output whose tests failed; a block is answered for its own. The table's 777 s are from before this; it was not measured again.
- A unit test may load the block whose data its own gets: real data is what ADR 0091 wants there, D02 no longer names it.
- The builder works with one model for all blocks: the routing by difficulty (cheap for small blocks) does not apply to a small project.
