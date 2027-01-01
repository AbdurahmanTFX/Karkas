# Karkas project: how to work here

Karkas keeps this project as a tree of blocks with explicit links. The cards (block.ksl) are
the source of truth and the code follows them. Work through the schema, level by level: do
not read or grep the whole code base.

## Pick the path by the size of the task
- Bug or small change (one place, a few lines): kk_locate "<words of the symptom>" names the
  blocks, files and functions to look at. Read those, fix, run kk_done. No
  schema change and no approval, unless you add a block, link, port or function. A bug counts as
  fixed when somebody else tried to break the repair (Bugs, below).
- Feature or a change of the structure: the order of work below, schema first.

## Find your way
- A new chat starts with kk_now (`karkas now`): goal, state, open tickets, decisions, what was tried, the
  next step, the blocks, in at most 3 KB. The program makes it; only decided, tried, next and done come from
  you, one line each while you work (.karkas/now.ksl keeps the last ones). After a finished task
  (kk_now(done=...), or a closed ticket) the user may clear the chat.
- Read code in pieces: kk_code(block, name) (`karkas code <block> <name>`) gives a function or a class with its
  file and lines, without a name what the block defines. What a chat has read is sent again with each later
  step: a file of 40 KB read once costs about 10K tokens a step. In Claude Code a hook refuses a whole code file
  over [limits] read_bytes and names the call to make; with offset and limit it lets it through.
- `karkas chat` shows what the chats of Claude Code on this project cost. From [limits] chat_tokens on a hook
  says, at the end of an answer, that a new chat is cheaper: after the task, not in the middle of it.
- The model of the chat: a medium one (Sonnet) for most tasks, a strong one (Opus) for design and for a bug the
  medium one failed at. `karkas ai connect claude --chat-model sonnet` sets it for the project, /model for a chat.
- Formulas (optional, `karkas spec`): what the small parts of the blocks guarantee, in claims a program compares. Where a
  project has them, kk_spec_search finds the place of a task without reading code, kk_spec_slice gives one part whole with
  what the parts around it guarantee, and whoever changed a part says with kk_spec_mark whether its formula still holds.
  Before you change what a part guarantees, kk_spec_card <block>:<part>.G1 names everybody who relies on it.
- `karkas fix` repairs what needs no model: a page that names a file which lies elsewhere, a forgotten include of
  the standard library. A ticket does it by itself before it starts the repair agent.
- MCP server "karkas": kk_overview, then kk_view <block>, kk_neighbors, kk_dependents,
  kk_path, kk_status. Without MCP: `karkas view [block]`.
- Block `a.b` is the folder blocks/a/b/: block.ksl (card) plus its code and tests.
  - In C/C++: `api/` (contract headers), `impl/`, `tests/contract/`.
  - In languages without separate headers (Python, JS/TS, Go, Rust, shell, Lua, etc.): put the block's
    files directly in `blocks/a/b/` (no `api/*.hpp` needed). A file is its own api: its public names
    (`export`, `pub`, a capital in Go, no leading `_`, shell `case "$1"` subcommands) are the contract.
  - Imported blocks name their existing files with `files` instead.
- Open the code of the blocks you work on and the api/ (or exported interface) of their linked neighbors, nothing else.
- Card syntax: kk_ksl_reference. The `rule` lines of project.ksl bind every block.

## Order of work (a new project or a new feature)
1. Schema first (and language when `lang auto`), no code.
   - If `project.ksl` has `lang auto`, choose the most fitting language(s) for the idea (e.g.
     `html css javascript` for a web app/site, `python` for ML/data/scripts, `cpp` or `rust` for
     a systems/high-performance engine, `go` for a CLI/network service) and say it with the first change: kk_propose_change(lang="python").
     Its approval writes `lang` and the usual commands of `karkas.toml`; look whether they fit.
   - Top level: 3-9 blocks; each group: 2-9 children; down to leaves (one job, one thread, up to
     ~400 lines and 6 ports, testable through its ports). Ids are short lowercase English words that
     say what the block is for (menu, game, render); purpose is one English sentence. Links
     (`call`, `use`, `in ... from=`) are written in the consumer's card.
   - Common parts are there already: where kk_shop is offered (a project without imported code), ask it before you
     design a cache, a login, sessions, a job queue, undo, retry, ... Its blocks have tested code in C++, Python and
     JavaScript. kk_shop(words="sign in") finds them, kk_shop(functions=["take()"], gives=["a job is not lost by a
     restart"]) answers a description line by line, kk_shop(needs=["keeps(session)"]) names the smallest choice that
     guarantees something, kk_shop(take=["login"], users=["api"]) proposes the change. Or put a card with nothing but
     purpose, `kind leaf` and `origin shop:login` into your own change: the program fills in the functions and the
     guarantees, and lays the code when the user has approved it. What such a block guarantees is fixed; without the
     line `origin` it is a block of your own. `takes=passwords,sessions` in that line says which blocks of this project
     it is handed: it names nobody in its code, so nobody else does. Where what is kept has to survive a restart, or several processes share it,
     add `base=sqlite` to the line origin (kk_shop: base=["sqlite"]); kk_shop(node="cache") names what a block can stand on. kk_shop(join=["a.get", "b.show.place"]) says
     whether what one gives fits what the other takes (which way y goes, the unit) and which ready block turns it.
     Its last line says what was looked through: the library as it is in the internet, where the user is signed in to it, or only the blocks
     on this computer and why; `karkas library login` is for the user. kk_shop(renew=["all"]) proposes the newer
     versions of those that were taken; code that was changed in the project stays, and after the approval the tests of the blocks beside them run. "not used here: f()" in kk_view: nothing calls it, leave it. W15: one ready block stands in the project twice.
2. Write the cards as one change: kk_propose_change with "+ @block <id>" records. It is checked
   before it is stored. "applied C-NNNN": it is on the cards, go on. "proposed C-NNNN": STOP, the
   user reviews and approves it (GUI tab Changes, or `karkas approve C-NNNN`). Approve yourself only
   when the user told you to.
3. Contracts: `inv` lines (one checkable guarantee each) and the public interfaces of the leaves.
   - C/C++: `api/` headers. The user freezes them with `karkas approve api`, which also generates
     CMake, skeletons, mocks and the probe.
   - Every other language: the `fn` lines of the cards are the contract; there is nothing to write in
     api/ and nothing to freeze. After `karkas approve L0` (it writes the starter files; also
     `karkas gen skel`) the blocks are implemented: `karkas implement all`, or by hand, the blocks
     others use first, then the entry block, the stylesheet of a page last.
   - A web page without a build step opens from its file: classic scripts (one global per block), no
     `type="module"`, and so are its starter files, also where another language stands behind
     JavaScript in `lang` (Python that makes its pictures). A page with a bundler may use modules: once the
     entry block's script has import or export, the starter files are modules too. Drift D11 names what a
     page loads and nobody wrote.
   - Several languages in one project: a line `lang python` on a block, or on the group around it, says what
     its code is written in. Without it the files and the calls between blocks tell; W16 names the blocks
     nothing tells it of, and they get no starter file until their card does.
4. Tests before code: contract tests of a leaf, one test case per `inv` (doctest in `tests/contract/`
   for C++; the project's `[test] command` suite such as `pytest`, `node --test`, `cargo test`,
   `go test` for other languages); they fail first.
5. Implement one leaf at a time (`impl/` for C/C++, or `blocks/<id>/` for other languages). A leaf
   imports/includes only its own files and the public interface of the blocks its card links to.
   Make its contract tests pass (`kk_run_tests <block>`).
6. After every step: `kk_check` shows 0 errors and the tests pass. Name the warnings you leave.
7. At the end: kk_done (below).

## Done
kk_done(summary) (`karkas done`) says whether a task is finished; "it should work" does not. It builds, runs the
tests, starts the program for some seconds on a screen of its own and looks at its window, and compares with the
snapshot taken before the task (each message of the user takes one; `karkas snapshot` by hand):
- [build], [start], [errors], [tests]: it does not build, it ended by itself, a card or the code is wrong, a test fails.
- [empty-window]: the window came up and has one colour.
- [stub]: a card names a call that the code made before and does not any more, or a new one it never makes.
  [no-body]: a header declares it and no file writes it. Write it, or change the card when it is not wanted.
- [unwritten], [untested]: a block of this task has no code, or its test checks nothing or is in no build.
Repair these and call it again. The notes below were there before the task: name them, they are not yours. A program
that has no window, or needs a server or a key: `[done] start = false` in karkas.toml.
In Claude Code a hook sends you back when files were changed and kk_done did not pass, twice at most. To stop for a
question only the user can answer, or when the same thing failed three times: kk_done(ask) with the question and what
was tried, then ask. `karkas undo` puts the project back as it was before the task, `karkas undo --list` shows how far
one can go; it is the user's word that asks for it.

## Who does the work
`[agents] mode` in karkas.toml. "tool" (a new project): you, in this chat; there are no agents of Karkas, and with
`auto_approve = true` a change of the schema that passes its check is applied at once. In a project with imported code
one that alters a function others call waits for the user all the same. "api", "mcp": the agents of Karkas, below.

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

## Roles for your own subagents
Karkas starts nobody in mode tool. When your client has subagents, you decide who works, on which model, and what comes first.
- kk_brief(role, block, task) gives the whole order, also for a subagent that has only a terminal: the role, what Karkas knows about the
  block, [fill] lines that are yours. Fill them with what you found and with numbers; an order with a [fill] left is not ready.
- architect designs the cards. worker builds or repairs one block. tester writes tests from the card without copying the code. checker
  tries to break what somebody else wrote. finder looks for the cause of a bug and repairs nothing. designer looks at the pictures.
- A small task needs none of them. One is worth it for a block that can be built alone, for tests that must not know the code, and for a
  second look: a bug is repaired when a checker tried to break the repair and could not.
- Two at the same time only on blocks that do not call each other. After a worker kk_review(block), at the end kk_done.
- A role of your own is a file .karkas/roles/<name>.md: `for:` when to take it, `base:` the role it stands on, `edits:` block, tests,
  cards or none when it differs, then your rules. The name of a role that is there: with itself as `base:` your rules are added,
  without one yours stand in its place.
- In Claude Code they are subagents karkas-<role> in .claude/agents (`karkas ai connect claude`, `karkas gen agents`).

## Imported projects (existing code and own build)
- Blocks name their existing files (`files`). A new block may name files that do not exist
  yet (warning W07): propose the card first, then write the files.
- Karkas never overwrites a project's own CMakeLists.txt; it adds what is new. A block written beside
  the imported code gets its impl/ files and the api/ folders they need behind the target that compiles
  its callers, at the end of its ticket and at kk_run_tests <block>; the answer names what was written.
  NOT IN THE PROGRAM means that it could not tell the target, or that the program does not build with
  the block: then the build file is yours. So is every other one, a Makefile for instance.
- NOT KNOWN whether the program has a block: the `[project] build_command` does not show what it
  compiles. CMake, Meson, ninja, make and a plain compiler call do; for another build name the
  compile_commands.json it writes in `[project] compile_commands`.
- Contract tests go into the project's own test suite. kk_run_tests builds with `[project]
  build_command` (when set) and runs
  `[test] command` of karkas.toml (set it once, e.g. `command = "build/test/run_all"`;
  extra configure flags go to `[project] cmake_args`). A project with its own presets or build
  tree sets `[project] build_command` (e.g. `"cmake --build --preset linux-release"`): Karkas
  then builds with it and configures nothing.
- Karkas's agents work inside imported blocks too (kk_task, kk_debug): a worker changes the files
  of its card in place; the public part of its headers is the contract (a new public function is
  a card change), the private part, inline bodies and new constants are free; data files of no
  block come to a block with `+ files <path>`. Its check is the project's own build and tests:
  a worker's build() compiles only its files (by compile_commands.json, seconds), and the full
  build and tests run once after the last block of the ticket. `[project] verify_command` (a debug
  build without LTO) makes that check quicker; the release build is then yours.
- Compiling is not proof: with `[test] dir`, `guide` and `command` a feature ends with a behaviour
  test that a tester writes in the project's own framework and the test command runs (it gets the
  ticket's test files in KK_TEST_FILES); a failing test goes back to the orchestrator.

## Uncut code (a box)
Old code nobody has cut into blocks lies in one block with `box open` and `files ./` (docs: `karkas import`). Its card says nothing of its
functions and nothing is checked inside. The libraries of others are `box closed`: use them, never change or cut them.
- Find the place: kk_locate "<words of the symptom>" names files and functions in the box, kk_code(box) its folders,
  kk_code(box, "lib/common") what is defined there, kk_code(box, <function>) one function.
- A small repair (a wrong condition, a missing check): change it in the box. kk_done names the files as a note.
- Behaviour changes, or something is added: first kk_cut(what=[files, folders or functions], id, purpose). It makes a card of the piece with
  what crosses its border: the functions others call, those it calls, variables, files and environment both sides touch. No file moves.
- The border: before you change the code write tests in tests/border/<id>/ that say what the piece does now, and on the card
  `border "<command that runs them>"` ({out} in it is an empty folder for what they build). kk_done runs them on the code as it was before the
  task and on yours. [behaviour]: they passed before and fail now. [border]: there are none, they fail on the old code, or they pass there
  even with the files of the piece broken: then they test nothing of it, or an installed package leads them to the present code. Load the
  piece from the folder the command runs in (PYTHONPATH=src, a relative import), and let the command make what git leaves out.
- A test of the border calls the functions listed under `fn` with what the program really gives them, and compares results a person can check.
  `border none "<why>"` only where no test can reach: a window, a device.
- New code is a block of its own with its own tests, not one more function in the box.
- The same test fails three times: kk_done(ask), say what you tried. A behaviour that is meant to change is the user's word: `karkas accept <id>`.
  After it change the tests of the border to the new behaviour.

## Changing an existing schema
- A new block, link, port or function is a schema change: kk_propose_change with
  "~ @block <id>" and then "+ <line>" / "- <line>". Never edit block.ksl or a frozen api/
  silently.
- Run kk_dependents <block> before touching an api/: a changed contract marks every dependent
  block for review. Its lines "handed" name the blocks that read data of this one without a link, because
  another block passes it on: a changed shape or meaning of the data reaches them too.
- Before removing a block or a link, kk_removal_impact <block> (or a->b): a dry run that lists
  the links cut, the code outside that still uses it and the new issues, and gives the change
  diff that removes it, to start your kk_propose_change with.
- Code calling a block that its card does not link to is drift (D02): fix the schema (change)
  or the code. kk_drift lists all drift.
- JavaScript, Python and other languages without declared types: say on the card of the block that makes data what is
  in it ("note texts: { title, hint }"). W14 names data another block gets and no note describes; D12 names a key that is
  read and that its maker does not give.
- D13 names a function a header declares and no file writes: it builds as long as nobody calls it. Write it or take it out.

## Stay on your task
Do only the task you were given. Another bug you notice on the way (another symptom, another cause):
do not fix it. Record it with kk_note_bug (what is wrong, where, the evidence), name it in your
report, and go on. It becomes an open ticket; the user (or the session that gave you the task) decides
when and by whom it is fixed. A subagent reports such finds to its main session the same way. When the
block already has an open bug ticket, kk_note_bug answers with it instead of a second one; and
kk_run_tests lists the failures that have open tickets as known — investigate one only if it is
your task.
What is left of the bug you repair is no such find: the same symptom, or the same cause by another
way, is your bug. Repair it too; when you cannot, report the bug as fixed in part and say what is
left. After a ticket it goes back there with kk_ticket_run(id, note).

## Bugs
Descend from the symptom: kk_overview, the suspect group (kk_view), its children, down to a
leaf. Rule blocks out with facts (kk_status, kk_probes, tests); if there is a ticket, append
the trail (kk_ticket_append). Fix inside one leaf; a contract change goes through a change.

A repair is as good as the cases its author thought of, so somebody else tries to break it before the
bug counts as fixed. In a ticket an agent does it before the ticket closes. After a repair of your own
give a subagent the symptom, the change and its tests, and let it write tests and no code; without
subagents do it yourself, as if somebody else had written the repair:
- the bug as a user meets it, then the same cause by other ways: another caller, another order, the
  other direction, the edges;
- random input with a fixed seed, at the sizes of the real program, its operations mixed in long
  sequences; state that is saved and restored, or made under one size and used under another;
- what has to stay: after every step nothing is lost, doubled or out of order. That it did not crash
  is not enough.
A small generator finds small cases only: with it you shorten a case, and check the repair with the
large one. What breaks the repair is the same bug: repair the cause, and try again.

## Commands
karkas view [block] | check | test [block] | done | snapshot | undo | change list|show <id> | approve L0|api|C-NNNN
karkas gen cmake|skel|mocks|guide|agents | import | gui
(karkas design / expand / implement / task / debug run Karkas's own agents; they need an
API key or mode mcp. Without them you do the same work by hand, following this guide.
`karkas design "<what to change>"` on a project with cards changes or corrects them and keeps the idea.)

Answer the user in the language they write in.
