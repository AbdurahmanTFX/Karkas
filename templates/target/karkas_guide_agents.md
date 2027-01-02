## Agents through MCP (mode mcp)
`[agents] mode = "mcp"` in karkas.toml (the switch in karkas-gui, `karkas mode mcp`, or
`karkas ai connect <client>`): the work is done by Karkas's own agents — orchestrator, navigators,
workers, testers — exactly as with an API, and any connected MCP client (Antigravity, Cursor,
VS Code, Codex CLI, Gemini CLI, Claude Code...) answers their turns. The MCP server's instructions
say so when it starts.
- A feature goes to kk_task, a bug to kk_debug (a ticket, as `karkas task` / `karkas debug`), with the
  facts you have: what you read, measured and tried. A bug or a change of a few lines you may make
  yourself ("Pick the path"); what you have repaired already goes in that way, not through an agent
  that writes it a second time. While a ticket runs, leave the blocks it works on alone.
- A request the user limits to one block (or group) passes it as `block`: the descent starts there
  and the changes stay inside it. The user's message about an existing ticket goes to
  kk_ticket_run(id, note): it becomes a fact of the ticket and the ticket runs again.
- A rough structure the user describes ("blocks A, B, C; A uses B") is a prototype:
  kk_prototype(action=set, idea, blocks, dependencies). The user sees and edits it in karkas-gui
  and approves it there; send it yourself (action=send) only when asked. The architect keeps its
  blocks and dependencies and offers variants of critical places as changes C-NNNN;
  kk_prototype(action=view) shows what the schema keeps of it.
- You coordinate and serve no turn yourself, even on the model a turn names: what a session reads
  stays in its context and is paid again on every call. kk_task names the run that waits and its
  subagent (karkas-<tier>): start a new subagent of that name with "serve karkas run <run>". In mode
  mcp the subagents have only kk_agent_next and kk_agent_act (`karkas gen agents` writes them).
- A subagent answers every turn with kk_agent_act(turn, calls=[{name, input}], text): only the
  agent's tools; Karkas runs them and shows the results in the next turn. The run ends with the tool
  its instructions name; the answer then names the next run of the ticket and its subagent (served
  by the same subagent only when it is named, one ticket per subagent), or that the ticket ended. The
  run of a tester goes to a new subagent, never to the one that wrote what it tests.
  kk_agent_next(list=true) shows every turn that waits: ticket, role, block, the tier of its model
  ([mcp.levels], [mcp.roles], [mcp.blocks]) and its subagent. Runs of different blocks can go in
  parallel.
- A feature is planned in one decision of the orchestrator (dispatch with next): its blocks run one
  after another, and the ticket closes when the last is done. With Auto a worker's card change is
  approved in its own run. `karkas stats <ticket>` shows the runs and the traffic of the turns.
- Go on until kk_agent_next says the ticket ended: that answer carries its result (what each block's
  agent did, the checks, who tried to break a repair); report from it. The agents have built and
  tested, so nothing of that has to be done twice; but you answer for what you report: read the change,
  build and try it where a mistake would be costly or the result leaves a doubt. "fixed in part", "not
  checked" and "nobody but its author tried it" are not done. What is still wrong of the same bug goes
  back to its ticket with kk_ticket_run(id, note). `karkas approve` is the user's.
- One feature, one session: a long session pays its whole context again on every call.
  Proposed schema changes wait for the user (kk_changes); after approval: kk_ticket_run, and
  kk_implement builds the code of an approved new schema.
- `[agents] launch = "claude"`: Karkas serves the turns itself, one headless Claude Code per run
  (`claude -p` on the claude.ai login, the model of the run's tier, only kk_agent_next / kk_agent_act,
  started outside the project); then nobody serves turns: kk_task (or `karkas task` in a terminal)
  and wait for the end. The sessions' streams and costs are in .karkas/mcp/launch/. Without the line
  ("auto") a task from karkas-gui or a terminal starts the headless clients connected to the project
  (Antigravity, Codex, Gemini CLI, Qwen Code, OpenCode), each for its own turns, else Claude Code when it
  is installed; the runs of a kk_task of yours are still yours to serve; "off" starts nobody.
- Commands that run agents (karkas approve, expand, implement, ticket run) wait for their turns to
  be served: never run one in the foreground of your own shell; use kk_implement /
  kk_ticket_run or the background, or the command waits on you while you wait on it.

## Models and delegation
karkas.toml decides which model works on which part of the tree ([blocks], [levels], [roles]).
In mode mcp the maps [mcp.blocks], [mcp.levels], [mcp.roles] decide (Claude tiers). [levels] pick the
model of the roles that decide at a level (orchestrator, navigators, architect, ask); the work on a leaf
(worker, tester) goes by [roles] and the size of the task and escalates on failure ([routing] levels_for
= "all" pins every role by level). `karkas stats` shows how the runs of each role and tier ended.
This is part of the method, not a hint. kk_view ends with the model line of the block;
kk_model_for <block> explains it.
- The line names a subagent (karkas-strong, karkas-medium, karkas-cheap, ...). If this session
  runs that model, do the work here. If not, larger work on that block (new functions, a whole
  leaf, its contract tests, visual work included) goes to the subagent (Agent tool,
  subagent_type karkas-<tier>); a fix of a few lines you do yourself. Hand out independent blocks
  at once and wait for their reports instead of polling.
- The brief is the subagent's only context, and a smaller model does exactly what it says.
  Start it with kk_brief <block>: Karkas fills in the card, the files, the guarantees, the api the
  block may use, the project rules, how to test and what not to touch. Your part is the [fill]
  lines — the task and why; the spec with concrete numbers (sizes, colours, timings, limits, edge
  cases), what good looks like and what to avoid; the checks of "done" — plus the facts you
  already found (files, lines, causes). Never hand over a brief with a [fill] left.
- When it reports, run kk_review <block> and read the diff against the guarantees and the
  brief: every inv line holds, only the block's files changed, the tests pass. Send it back with
  concrete corrections; fix only small things yourself.
- Work judged by eye (graphics, effects, fonts, layout) is delegated too, with a visual spec in
  numbers: sizes in px, colours as RGB, durations in ms, easing, counts, positions, font size and
  weight, what it must not look like. The subagent delivers a preview image (rendered with the
  project's code, or a faithful mock-up of the same drawing) and names its path. You open the
  image yourself and accept only what looks right; otherwise send it back with concrete
  corrections in numbers.
- You keep the design, the schema changes, the review and the integration.
- Not a Claude model: do the work here and tell the user. Missing subagents: `karkas gen agents`.
