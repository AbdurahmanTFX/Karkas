# 0085 — A ticket finishes by itself: the state before the work, one agent for the build, a check before closing

Status: accepted

## Context

A platformer of eleven blocks (Test_game, mode `mcp`, Antigravity) did not build. Four tickets asked for the same
thing ("build the project", "the build fails, fix it"), the human pressed Continue again and again, the quota of the
subscription ran out twice, and the game still did not start. The journals show where the tokens went:

1. **The build was repaired one block at a time.** The orchestrator picks a leaf; its worker sees its own folder and the
   api/ of its neighbours. A build breaks between blocks: a header nobody wrote, two guesses of one signature. Every
   worker repaired its half against the other half as it was.
2. **What was broken before counted as the worker's failure.** After a leaf was done the whole project was tested; any
   error, also one in a block nobody had touched, was a REGRESSION: the plan was lost and the ticket escalated. The
   same errors sent workers up the tiers.
3. **The order of a plan was the model's guess.** `app` was worked on before the blocks it includes.
4. **Two blocks had no api/ header.** Their cards name their functions. A worker may not write a header of a frozen
   project, so it asked for a card change that changed nothing in the card.
5. **"Done" was believed.** The orchestrator closed T-0003 as done while the build was broken, and the game builds
   today without opening its window: the card of `app` calls `window:launch`, its code never does.
6. **A quota ended the run, and the next Continue spent the rest of it.** The client had said when it resets.

## Decision

1. **The project is checked before the first agent.** `ITestService::check_project()` builds everything, goes on after
   errors (`ninja -k 0`) and tests what builds. `Baseline` keeps what was broken. From then on a *regression* is what
   was seen whole before and fails now: a block that did not build, or uses one that did not, was not seen. A build
   that names no block is whole or not as a whole.
2. **A missing header comes from its card.** When the build fails, `write_missing_api` writes `api/<block>.hpp` for a
   block that has code, `fn` lines and no header, if every type of the lines is known; nothing is written when the
   project builds without it. A worker of a block without a header may write it: there is no contract to break yet.
3. **The repair agent** (role `repair`, prompt `repair.txt`, tier of `worker.medium` unless `[roles] repair` says
   otherwise, `max_steps_repair` 60) works on all blocks at once: `Sandbox::project_wide`. It writes `impl/` and
   `tests/unit/` of every block in the scope of the ticket, a header that does not exist yet, and a tester's test only
   while that file does not compile. A frozen api/ keeps its declarations unless `auto_approve` is on; cards change only
   through a proposal. It gets the errors sorted by block, the cards and headers they are about and the sources that
   do not compile. The program checks after each session: no line less than before means the next tier; at most three
   sessions in a row and four in a run. It is used
   - at once, without the orchestrator, when the ticket asks for the build (`build_ask`: the words of the request) and
     the project does not build or leaves out calls of its cards; a request that asks for more goes to the
     orchestrator after it;
   - before a worker whose block uses one that was broken;
   - before closing, when something is left.
4. **A plan is sorted by the links** (`dependency_order`): a block after the blocks it uses; two that use each other keep
   the order of the plan.
5. **A worker's part is done when its block builds and its tests pass** and nothing that was whole fails. What its work
   broke elsewhere no longer ends the plan: it is noted, and the next block of the plan or the check before closing
   settles it.
6. **A ticket of finished work closes after a check of the whole project.** What holds it: a block in scope that does
   not build, a regression anywhere, a call of the card of a changed block that its code never makes (D10; for a build
   ticket: of any block). Then the repair agent gets it, and if something is left the ticket is escalated and names
   it. Failures from before the ticket and blocks outside its scope are notes in the result, not a reason to hold it.
   `close` with "not a bug", "duplicate" or "won't fix" is not checked while nothing was changed.
7. **D10 (warning)**: the card has `call X:fn`, X has code, and no file of the block names `fn`.
8. **A quota is waited for.** `quota_reset_s` reads when it resets. Within six hours the client is paused
   (`.karkas/mcp/paused/<client>`), the turn keeps waiting, its time counts neither for `mcp_wait_s` nor for the time
   limit of the run, and a session starts 20 s after the reset. A later reset stops the run as before (ADR 0083); a
   Continue before it says the time and starts no session. Another client is not held: after Stop and
   another AI for the role, Continue goes on at once. A limit that does not say when it resets pauses its client for `limit_retry_s`.

Projects with imported blocks (`dir`/`src` of foreign code) keep the flow of ADR 0017: their build can take minutes and
their blocks are checked by compiling their files. Requests given by hand to the tester or the architect (`--agent`) are not checked either.

A turn shown to an MCP client has 49,000 bytes at most: Claude Code and OpenCode cut a tool result at 50,000 characters. A
longer one loses its middle, and the context of a repair is made to fit.

## Measured

The platformer as it was before T-0005 (six blocks without a header, 72 error lines, `app` without its window), the words of
that ticket, claude-sonnet-5-5 for every role, one run each, checked from clean copies:

| | starts | time | price | builds | tests | opens its window |
|---|---|---|---|---|---|---|
| Karkas 0.3.1-beta.1 | 3, stopped there | 463 s | $0.47 | no, 3 blocks repaired | - | no |
| with this decision | 1 | 164 s | $0.63 | yes | 47 of 47 | yes |
| one agent without Karkas | 1 | 128 s | $0.46 | yes | 44 of 47 | no |
| the same agent, asked again for the tests and the window | 2 | 219 s | $0.78 | yes | 47 of 47 | yes |

## Consequences

- Every ticket starts with a build and ends with one. Both are incremental and cost no tokens.
- The rule "a worker writes only its own leaf" has one exception; the line for the card of `libs.agents` is the change C-0002.
- A ticket can stay "fixing" for hours while a quota is away; Stop ends the wait as it ends any other.
- `.karkas/mcp/paused_until` of older versions is no longer read.
