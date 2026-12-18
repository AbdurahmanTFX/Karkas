# 0083 — A block is checked by its own build, a quota stops a run at once, the last step is said

Status: accepted

## Context

The platformer (Test_game, T-0004 to T-0006: "build the project", "fix the errors until it builds") stopped again and
again, and the human pressed Continue each time. Its logs showed three causes, none of them the model's fault alone:

1. **The whole project's build judged one block.** The worker of `physics` added the missing `api/physics.hpp` and
   reported done; physics compiled. The check after the report (`build_and_test({block})`) built every target of the
   generated CMake and failed on `level`, `entities`, `player` and `audio`, which the ticket had not reached yet: the
   attempt counted as failed. In a project where several blocks are broken no worker could ever pass, and its own
   `build()` showed the other blocks' errors as its own.
2. **A quota looked like silence.** Antigravity's session ended with `RESOURCE_EXHAUSTED (code 429): Individual quota
   reached ... Resets in 2h1m39s`. The launcher started it once more (the same error), then left the turn waiting for a
   client for `mcp_wait_s` (30 minutes), and the ticket ended with "Antigravity did not answer turn ... in 1800 s:
   open it on this project": the cause was in karkas.log only.
3. **The orchestrator ran out of steps reading.** Its 8 steps went to status, cards and history of every block, some
   twice, and it ended with "no decision (max_steps)". Nothing told it that its last step had come.
4. **The code guessed its include paths.** Six of nine leaves had no api/ header, and the others included neighbours
   as "input/api/input.hpp" or tried "../../shared_types/api/types.hpp" with `__has_include`: the generated CMake puts
   each block's api/ folder on the include path, and no prompt said so.

## Decision

1. **The check of named blocks builds their targets.** For a project whose CMake Karkas generates,
   `TestService::build_and_test(blocks)` builds the blocks' own targets (`<block>`, `<block>_tests`,
   `<block>_integration`, `code::cmake_targets_of`); CMake builds what they link. The worker's check after its report
   and its `build()`/`test()` tools see the errors of its block and of what it depends on, not of the others. A group,
   an unknown block or one without a target builds the whole project, as before; so does the ticket's last check and
   `run_tests` of the project (no block named). `runner::BuildOptions::targets` takes several targets.
2. **A session that ends on its client's quota stops its run at once.** `RunLauncher::quota_reached` reads the error
   line (RESOURCE_EXHAUSTED, quota, 429, too many requests, rate limit, usage limit; the client's `short_error` when it
   gives one). The waiting turns of that run are failed (`McpQueue::fail`; the provider's wait ends with the reason),
   no second session starts, and the ticket says: "<client> reached the limit of its subscription: "<its text>". Give
   the agents another AI (karkas-gui: Project -> Who works where) and continue, or continue when the limit resets".
   With ADR 0081 the ticket then runs again on the other AI.
3. **The last step is said.** When an agent's next answer is its last (`max_steps`), the tool results end with "This
   is your last step. End it with the tool that finishes your work ...", for every role.
4. **The worker of a C++ block is told the include path**: the api/ folders of its block and of the blocks it uses are
   on it, a header is included by its file name, and the fn lines of the card are declared in api/<name>.hpp.

## Consequences

- A ticket that repairs a broken project goes block by block as the orchestrator planned: a block's fix is accepted
  when its own build and tests pass; the full build at the end of the ticket still shows what is left.
- A quota costs seconds instead of half an hour, and the reason is in the ticket, the chat and the GUI.
- An agent may decide with less reading at its last step; a run that would have ended with nothing ends with a
  decision or an honest report.
