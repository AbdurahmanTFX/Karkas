# Karkas — progress by stage

## Stage 0 — repository skeleton
- Folder layout of 19.1, CMakeLists + CMakePresets (dev, release, asan, headless),
  cmake/{Dependencies,ThirdPartyTargets,Warnings,Sanitizers,KarkasHelpers,EmbedFiles}.cmake.
- Dependencies: system packages first (sqlite, curl, fmt, spdlog, toml++, xxhash,
  tree-sitter, glfw); FetchContent with pinned hashes for nlohmann_json, doctest,
  CLI11, reproc, tree-sitter-cpp, ImGui docking, imgui-node-editor, ImGuiColorTextEdit.
- `karkas --version`, CLAUDE.md, .clang-format, .clang-tidy, .gitignore.
- compile_commands.json is symlinked into the repo root by the dev preset.

## Stage 1 — data model and KSL (kk_core)
- Generic record lexer/parser (4.5) with file:line:col errors (S01–S07),
  typed records (project, block, ticket, report, change), canonical writer (4.8),
  comments preserved as trivia, checks E01–E08 and W01–W06 (4.6), `karkas check`.
- Tests: 71 test cases in kk_core_tests; every E and W code has a dedicated test;
  round trip of every fixture .ksl file is byte-identical.

## Stage 2 — index and views (kk_index)
- DDL of 7.1 (plus test_results, facts tables and runs.journal / probes.link /
  tickets.title columns, see docs/adr/0003), WAL, one writer.
- Full and incremental indexing by xxh3 fingerprints; code facts cached by content hash;
  runs/probes/tickets/approvals/test results loaded from .karkas/.
- Queries of 7.3, lifted links (3.6), L0/L1/L2 views with golden files
  (tests/golden/views), token budget checks (estimate) L0 ≤ 800, L1 ≤ 600, L2 ≤ 1200.
- `karkas index [--watch] [--full]`, `karkas view`, `karkas query`.
- Karkas describes itself: project.ksl + block.ksl in libs/* and apps/*;
  `karkas view` works on this repository.
- Timing (debug build, synthetic 44 blocks / ~20k lines, no code analyzer):
  full 31 ms, unchanged 15 ms, one file changed 28 ms.

## Stage 3 — MCP server (kk_mcp)
- JSON-RPC 2.0 over stdio, one message per line: initialize (version negotiation,
  capabilities.tools, serverInfo, instructions), notifications/*, ping, tools/list,
  tools/call; parse/invalid-request/method/params errors.
- Tools of 15.3: kk_overview, kk_view, kk_children, kk_neighbors, kk_dependents,
  kk_path, kk_search, kk_history, kk_status, kk_probes, kk_drift, kk_ticket_view,
  kk_ticket_append, kk_run_tests (only when a test pipeline is wired in).
- Ticket store in kk_core: append-only files, lock files, path view (10.1, app. D),
  budget folding (10.4).
- `karkas mcp [--project <dir>]`: stdout is protocol only, logs go to stderr/.karkas/karkas.log.
- Golden session: tests/golden/mcp/session.{in,out}.jsonl.
- Not verified here (manual): MCP Inspector and `claude mcp add karkas -- karkas mcp --project <dir>`.

## Stage 4 — model clients and accounting (kk_llm, kk_metrics)
- Anthropic Messages API client: tools/system/messages, cache_control markers
  (max 4, ttl 5m/1h), output_config.effort, optional server-side refusal fallback,
  usage incl. cache_creation/cache_read, verbatim replay of assistant blocks
  (thinking signatures), retries on 429/5xx/529 and transport errors with
  exponential backoff honouring retry-after (≤ 5 attempts), no retry on 400,
  count_tokens endpoint. API version header 2026-10-21 (docs/adr/0005).
- OpenAI-compatible client (POST {base_url}/chat/completions, function calling).
- Record/replay at HTTP level (RecordingTransport never stores keys; ReplayTransport,
  optional strict request matching); KARKAS_LLM_RECORD / KARKAS_LLM_REPLAY.
- kk_metrics: run journals .karkas/runs/*.jsonl with an active marker, cost formula of
  16.2 with per-model cache price overrides, unpriced cloud model = error, local = 0,
  `karkas cost [--by] [--since]`, `karkas llm ping|tokens`.
- Replay tests: plain answer, tool use, 429 (retry-after), 500/529/transport error, 400,
  persistent 529, request shape. Not run here: the live smoke call (`karkas llm ping`)
  and the cache_read growth check — they need ANTHROPIC_API_KEY and spend money.

## Stage 5 — code analysis, generation, runner (kk_code, kk_runner)
- tree-sitter-cpp: includes (quoted/system), declarations of api/ (class, struct, enum,
  alias, functions, methods with parameter counts, pure virtual flag, signatures),
  definitions and called names in other files; facts cached by content hash in the index.
- Drift checks D01–D09 (D01–D05, D07 errors; D06, D08, D09 warnings; D04 parameter count
  and stale CMakeLists are warnings). Each has a deliberately broken variant of the
  reference project in libs/code/tests/drift_test.cpp.
- Generation: `karkas gen cmake|mocks|probe|skel|all`, `karkas init`. CMakeLists.txt per 5.5
  (leaf/shared → STATIC or INTERFACE, PRIVATE links from the consumer cards, groups →
  INTERFACE, entry → executable, tests per leaf with labels id+ancestors, integration tests
  per group, cmake/user.cmake), karkas-hash line for D07. Mocks implement the neighbor
  interfaces with call records and on_<method> handlers. Probe header KK_PROBE (lock-free
  ring + background flush, KK_PROBES=0 for zero cost).
- Runner: reproc++ with deadline, terminate/kill, cleaned environment (whitelist, no
  *KEY*/*TOKEN*/*SECRET*), cmake configure/build, `ctest -V` parsing into per-block
  contract/unit/integration counts and failing test cases, log compression (errors only,
  deduplicated, ≤ 40 lines).
- The reference project tests/fixtures/wavkit now has real code (13 code blocks), builds
  with the generated CMake, its 21 test cases pass, the program runs and writes probes;
  a leaf without a link fails to compile when including another leaf's api.
- Karkas checks itself: 0 errors (warnings: orphan support files, heuristic D09).

## Stages 6–7 — agents, tickets, routing (kk_agents)
- Role prompts in templates/prompts (appendix B + a KSL reference), overridable per
  project in .karkas/prompts/<role>.txt.
- Agent loop (9.4): tools → system (cache marker) → stable context (marker) → task;
  the marker moves to the newest tool results; limits: steps, tokens, timeout; one nudge
  when the model answers in prose; refusal handling; journal per run, runs table.
- Sandbox (9.5): '..', absolute paths, symlinks pointing outside, writes to api/ (with the
  needs_contract_change hint), unlinked api/ and other blocks' impl/ are refused; the
  tester never reads impl/; build/test run through kk_runner with a cleaned environment.
- Tools of all roles (9.3), router (11.2) with self-tuning (11.4), escalation (11.3):
  two failed attempts → next tier, budget/steps exhausted → next tier, strongest tier
  failed → ticket escalated; "fixed" with failing tests counts as failed.
- Tickets: descent root → navigators → leaf with path views (10.1), not_here (twice on a
  level → one level up, stronger navigator), needs_contract_change → pending @change,
  ask() (10.5), regression after a fix (12.4), hist line written by the program (3.10),
  result section with cost.
- 13.1: design (stop) → approve L0 → expand --all → approve api (freeze + gen probe, skel,
  mocks, cmake) → implement (testers, workers in parallel, composition root by a medium
  worker, integration testers for groups, final test run). @change approval applies the
  diff, unfreezes changed contracts and marks dependents needs_review.
- CLI: design, expand, approve, implement, test, task, debug, ask, ticket list|show|run,
  change list|show|reject.
- Tests (scripted model responses, no network): sandbox escapes one by one, loop limits,
  descent with trail lines as in 10.2, escalation cheap→medium→strong→human, not_here,
  contract change + approval, ask, tester without impl/, design flow, and a real build
  where the injected ring wraparound bug is found by descent and fixed (contract tests go
  from failing to passing). The orchestrator and navigators never receive code (checked on
  the recorded requests).
- Not verified here: "idea → working wavkit" with real models (needs an API key and money).

## Stages 8–9 — GUI (kk_layout, karkas-gui)
- kk_layout: ILayoutEngine with a built-in Sugiyama engine (cycle removal, longest-path
  ranks, dummy nodes, barycentric crossing reduction, coordinates without overlaps;
  rankdir LR) and a Graphviz dot engine compiled when libgvc/libcgraph are found
  (not built here: Graphviz is not installed, docs/adr/0002). Layout cache by structure
  hash (.karkas/cache/layout), manual positions in .karkas/layout/<view>.json win.
  "All levels" lays groups out as boxes around their children.
- karkas-gui: Dear ImGui docking + GLFW + OpenGL 3.3 + imgui-node-editor +
  ImGuiColorTextEdit. Left: block tree with status dots; center: schema of the current
  level (pins = ports, lifted links, colors of 14.5, pulsing yellow while an agent runs,
  orange border = needs_review), breadcrumbs, double click group → enter, leaf → code;
  right: inspector (card, ports, invariants, history, files, model view) and read-only
  code view; bottom tabs: tickets (trail), agents (active and recent runs), build & tests,
  costs (by block/model/ticket, cache-read share), drift, changes (approve/reject).
- Editing (stage 9): add/remove block and port, drag a link (out → in writes
  "in ... from=", fn → "call"), delete a link, rename (folder moves, references follow),
  split, merge; every edit is shown as a KSL diff first, applied only if the schema checks
  pass, and can be undone (kk_agents edit ops, tested in libs/agents/tests/edit_test.cpp).
  Manual node moves are saved; "open in editor" runs editor_command detached.
- Threads: the index, layouts, file reads and edits run in a worker thread; the GUI thread
  only reads finished models. Live updates through inotify. Cyrillic font with glyph
  ranges, HiDPI content scale.
- Measured under Xvfb (debug build, software GL): a 44-block / ~20k-line project opens in
  ≈0.35 s with an existing index and ≈0.95 s from scratch; idle CPU 0% over 10 s.
  Screenshot: docs/screenshots/stream_level.png.

## GUI addition — settings, language, block sizes (docs/adr/0008)
- Menu "Karkas → Settings…": interface language (English / Русский, default from LANG),
  default block size (0.6–2.5), interface text size; saved to ~/.config/karkas/gui.json.
  All panels, menus, dialogs, tabs, kinds and statuses are translated; window ids are
  language independent ("Блоки###Blocks").
- Blocks on the schema are resized by the corner grip (same size on screen at any zoom);
  sizes are saved with positions in .karkas/layout/<view>.json ([x, y, w, h]); minimum
  120 × 56. The text scales with the block, long lines end with "…", ports that do not fit
  fold into "+N". Context menu: "Reset size"; background menu: "Auto layout (reset positions
  and sizes)"; settings: "Reset block sizes in this view".
- Headless checks: `--lang en|ru`, `--block-scale F`, `--settings`, `--drag x1,y1,x2,y2`
  (scripted mouse drag). Verified under Xvfb: both languages; scale 0.6 / 1 / 2; dragging a
  block far below the minimum stops at 120 × 56; enlarging unfolds the hidden ports; sizes
  survive a restart. kk_gui_tests: translations complete, settings round-trip and clamping.

## Stage 11 (first part) — import of existing projects (docs/adr/0009)
- Card directive `files` (leaf/entry/shared): a block over existing files that stay in place;
  E09; index roles by extension; drift checks, statuses, generation and agents aware of it.
- `karkas import [--dry-run|--apply] [--exclude DIR]`: deterministic cut of C/C++ code into
  groups (folders) and leaves (file pairs), fn ports from public functions, call/use links from
  calls and includes, purposes from header comments; proposes a @change for approval.
- `karkas init` in a folder with code keeps its C++ standard and suggests `karkas import`.
- GUI: call/use links between two blocks drawn as one line with a tooltip; at most 10 pin rows
  by default; an empty schema explains what to do.
- Verified on tests/fixtures/legacy (golden, clean schema and drift, approval through a change)
  and on a copy of a real 4.5k-line raylib game: 3 groups, 16 blocks, 120 links, 0 errors,
  0 warnings, 0 drift.
- Not done: agents inside imported blocks, clustering of big folders, `--describe` with a model,
  type-aware call matching.

## GUI addition — focus, open in place, address bar, projects (docs/adr/0010)
- Links colored by the block they start at (setting: by block / by link kind); hover focus
  dims the rest; Shift+click keeps links of several blocks lit.
- Shift+double-click opens a group in place with its whole subtree in a frame; the frame's
  top edge is a path bar that closes the group (layout_nested in kk_layout, tested).
- Pins flow left to right (inputs left, outputs right): call lines no longer cross blocks.
- Address bar like a file manager (click a part, or type a path).
- "Open project…" (Ctrl+O), recent projects, start without a project, open folders in the
  file manager; `karkas gui` outside a project opens the picker.
- Headless checks: --script with move/click/dclick (shift)/drag/wheel/type/key; verified by
  screenshots on a 4.5k-line imported game and wavkit.

## GUI addition — IDE layout and look (docs/adr/0010, addendum)
- Dark IDE theme, UI/heading/monospace fonts, ~35 vector icons rasterized into the font atlas.
- Activity bar + side bar (explorer with icons, status dots, filter, context menu; search over
  blocks, purposes and ports; schema changes with a colored diff and approve/reject; settings),
  editor tabs (schema with an icon toolbar; code files, read-only, monospace), inspector with a
  colored KSL card and a project overview, bottom panel with icon tabs and counts, status bar
  (drift counts, working agents, highlight, language switch).
- Blocks in their own colors (title band, tinted body, status dot, problems on the border);
  links start in the block's color; "All levels" uses the opened-in-place view (wheel zoom
  everywhere). Checked by screenshots in both languages.

## Addition — models per level and block, settings window, links, new project (docs/adr/0011)
- karkas.toml `[levels]` (tier per level of the block tree, 0 = the project) and `[blocks]`
  (tier per block and everything inside it); order block → level → [roles]/routing, for every
  agent on that block; the journal says what pinned the model. `[models.*] api_key_env` names
  the variable with the key of that API (several providers side by side, keys never in files).
- `core::set_config_value` edits karkas.toml one key at a time, keeping comments; tests.
- GUI: settings in a separate window (gear, Ctrl+,) with pages Appearance / Schema / Models and
  API / Help. Models page: APIs (add, edit, delete; key variable set or not, never the key),
  model of each level, blocks with their own model, role defaults. Schema toolbar: model chip
  for the level shown and the selected block; inspector: MODEL section.
- Links: right click on a line removes one of its links or all of them; Delete removes the
  selected line; one KSL preview for the whole removal.
- New project from the GUI (Karkas → New project…, Ctrl+N, or the Create tab of the project
  window): a new folder, or an existing folder (with code: the import is proposed at once).
  `code::init_project` is shared with `karkas init`; tests.
- `karkas approve api` also clears needs_review of blocks without an api/ (the entry).

## Addition — guide for coding agents, MCP write side (docs/adr/0012)
- templates/target/karkas_guide.md: the Karkas method for an agent; written into CLAUDE.md by
  `karkas init` / GUI New project, refreshed by `karkas gen guide` (managed block, the user's
  text is kept); MCP instructions point to it; tool kk_guide returns it.
- MCP tools kk_ksl_reference, kk_check, kk_propose_change (checked, stored as C-NNNN for the
  user to approve; never applied), kk_changes. `agents::check_diff`, `agents::propose_change`.
- Tests: guide block idempotence and user text kept, check_diff writes nothing, propose_change
  refuses broken or empty diffs, MCP tools and golden session; end-to-end `karkas mcp` on a copy
  of Flappy-Birds (proposal stored, broken one refused, stdout only protocol lines).

## Addition — models of karkas.toml for external agents (docs/adr/0013)
- `agents::model_for` / `route_block`: the model of a block as Karkas's own agents pick it
  ([blocks] → [levels] → [roles] / routing); the engine uses the same `route_block`.
- MCP tool kk_model_for(block?, role?): tier, model, reason, and the Claude Code subagent to
  delegate to (or "not a Claude model").
- `.claude/agents/karkas-<tier>.md` with `model:` from [models.<tier>] for every Anthropic tier:
  `karkas gen agents`, `karkas init`, GUI New project; the GUI rewrites them when an API is saved
  or removed. Hand-written files (no karkas:generated) are kept, stale generated ones removed.
- Guide section Models and MCP instructions: call kk_model_for, delegate to the subagent.
- Tests: resolution order and reasons, non-Claude and undefined tiers, unknown block/role, MCP
  tool wiring, subagent files (rewrite, keep, remove, names); end-to-end `karkas mcp` on a copy
  of wavkit with [levels]/[blocks].
- Not verified here: Claude Code actually delegating to the generated subagents (manual).

## Addition — benchmark method B with the Karkas method, subscription runs (docs/adr/0014)
- B: `karkas init` in S1, guide in CLAUDE.md (and --append-system-prompt-file under --bare),
  subagents of the tiers through --agents, MCP; self-approval counted as interventions.
- `karkas bench run --auth subscription`: claude.ai login (API key removed from the child's
  environment, `runner::RunOptions::unset_env`), user settings/skills/MCP left out; results carry
  `auth`, the report lists subscription runs apart (estimated costs). A: --strict-mcp-config.
- Tests: command lines of A/B × api/subscription; S3 run of method B with a fake `claude`
  (Karkas frame written, the API key never reaches it, results JSON); runner unset_env.

## Addition — fixes from the Blobby Volley 2 experiment (docs/adr/0015, 0016, amendments of 0013, 0014)
- Import of real code: the analyzer no longer aborts on class template specializations
  (`struct X<T, true>`); `karkas edit add-group | move | rename | purpose | remove` (op_move,
  op_set_purpose) to regroup an imported schema.
- Schema first in imported projects: a listed file that does not exist yet is W07, not E09.
- The project's own build (CMakeLists.txt not generated by Karkas): `approve api` freezes without
  generating a build; kk_run_tests / `karkas test` build it as it is and run `[test] command`
  (or ctest), output compressed; new keys `[project] cmake_args`, `[test] command`.
- Delegation: kk_view ends with the model line of the block; guide, MCP instructions and
  kk_model_for make handing over to karkas-<tier> plus a review against the card a rule; a guide
  section for imported projects.
- MCP: every tool call is logged with its time; logs flush on info (the server is ended by a
  signal, buffered lines were lost).
- Bench: stream-json saved per session, tokens per model and tool calls in results, a "tools and
  models" section in the report; agents' builds get KARKAS_DOCTEST_DIR (generated CMakeLists read
  it). Hidden tests (outside the repository): "feedback above 0.99 is clamped" — it catches the
  incomplete echo fix of the wavkit pilot's method B (11/12), which the old suite passed.
- Tests: W07 and a schema-first proposal, own-build test service (command ok / failing / not
  configured, CMakeLists never written), approve api with an own CMakeLists, op_move/op_set_purpose,
  model line in kk_view, stream-json parsing and report.

## Addition — cheaper Karkas sessions (docs/adr/0017)
- Measured on the Blobby logs: B paid +53% cached tokens on small fixes (heavy start ~50%, large
  kk_view/kk_check answers ~28%, orientation turns ~22%).
- Short guide in CLAUDE.md (path by task size) + full method in kk_guide; shorter MCP instructions.
- kk_locate / `karkas query locate`: ranked blocks with files and symbols for the words of a
  symptom (IDF, strict morphology, general synonyms, top-3 words decide).
- Views group repeated calls (L1 external, L2 callees/callers); kk_check summarises warnings.
- Delegation only for larger work; wait for subagents instead of polling.
- Tests: locate on wavkit and on imported code with symbols, kk_locate over MCP, issues_summary,
  card order of L2 neighbours kept (wavkit golden views unchanged).
- Experiments (outside the repository, karkas-bench/blobby2): bug hunt with 5 injected bugs and
  hidden tests — Sonnet: A 5/5 $0.28, B 5/5 $0.45; Haiku: A 5/5 $0.085, B 4/5 $0.086.

## Addition — briefs and reviews for delegation, batch edits (docs/adr/0018)
- kk_brief / `karkas brief`: the deterministic part of a subagent's brief plus [fill] lines (task,
  spec with concrete numbers, done-when) that the delegating model must complete.
- kk_review / `karkas review`: guarantees checklist, changes outside the block flagged, the diff of
  the block's files, its issues and test status.
- `karkas edit batch`: a script of schema edits in one process.
- Guide: never hand over a brief with a [fill] left; accept only after kk_review.
- Tests: brief of a wavkit leaf (files, guarantees, neighbour api, tests), review in a git copy
  (inside and outside changes, diff), edit scripts (quotes, failures stop with the line).

## Addition — stay on the task (docs/adr/0018, amendment)
- kk_note_bug: a bug noticed on the way becomes an open ticket (origin agent) and is named in the
  report, not fixed. Rule in both guides, MCP instructions, subagent prompt and kk_brief.
- Bug hunt rerun of B on the optimised Karkas (before this rule): Sonnet 5/5 for $0.26 (was $0.45;
  A $0.28), Haiku 5/5 for $0.057 (was 4/5 for $0.086; A $0.085). In both runs the replay session
  also fixed the network bug, so the network session was stopped.

## Addition — stopping agents, clearing panels, orchestrator chat (docs/adr/0019)
- Stopping: process flag (`core::request_cancel`, SIGINT/SIGTERM in the agent commands; a second
  signal quits at once) and per-run stop files (`metrics::request_stop`); the loop ends with
  `cancelled`, curl aborts the request in flight, back-off gives up; no retry or escalation, the
  ticket gets a note and is `open` again, exit 130. Active markers carry the pid.
- GUI agents tab: Stop (this agent), Stop command (SIGINT to its process), Kill after 5 s.
- Bottom panels: × per row and "Clear list" (tickets, runs/costs, test results) with Restore;
  display only (`.karkas/cleared.json`), journals/tickets/karkas.log untouched; newer activity
  shows again.
- Orchestrator chat (Ctrl+Shift+O): messages run `karkas task` / `karkas debug` / `/<agent command>`
  as a child process; progress streams in; result with next steps (ticket, continue, approve
  C-NNNN); Stop / Kill; history in `.karkas/chat.jsonl`.
- Tests: cancel scopes, retries, stop files, loop and engine (stopped worker, SIGINT during a
  navigator), cleared rows, chat with a fake `karkas`. Checked by hand: SIGINT during a hanging
  model request (< 0.1 s, exit 130), GUI under Xvfb (chat task, Stop, clearing).

## Stage 10 — benchmarks (harness)
- bench/wavkit: task description spec.md (exact CLI and formats), five S2 extensions
  (s2_tasks.txt), five S3 bugs as exact-text patches (ring wraparound, double gain, no clip
  protection, echo feedback overflow, byte order), an example of hidden acceptance tests
  (hidden_tests.example/run.py: 11 S1 tests + 5 S2 tests; the reference passes all S1).
- `karkas bench run --scenario s1|s2|s3 --method A|B|C --model <m> --reps N`: fresh copy per
  run, unique marker at the start of every prompt, method A strips .ksl/.karkas, B adds the
  Karkas MCP server, C runs the Karkas pipeline (approvals counted as interventions);
  then build + hidden tests (path from `[bench] hidden_tests`); results in
  bench/results/<date>/<scenario>-<method>-<n>.json. Claude Code data from its JSON result
  (total_cost_usd, usage, modelUsage).
- `karkas bench report`: medians and min–max per scenario/method/model, cost by role for C
  (where the tokens go, 17.8); report.csv, report.txt, report.html.
- Tests: Claude Code JSON parsing, bug patches apply, report aggregation, and an end-to-end
  S3 run of method C with a scripted model (build + hidden tests).
- Not done: the measurements themselves (need an API key and money: ≥ 3 runs × 3 methods ×
  3 scenarios). The hidden tests must be copied outside the repository first (17.6).

## Addition — contract-change requests without an applicable KSL diff
- A worker may ask for a contract change while sending a unified diff of `api/` (or nothing)
  instead of a KSL card diff. `parse_diff` used to fail silently, the descent created an empty
  @change, approval applied it with no effect and the next run repeated the same descent.
- The `report` tool refuses a `proposal` that is not a KSL diff (not terminal), so the model
  corrects it in the same run. The descent turns a proposal into a @change only through
  `propose_change` (changes a card, passes the schema checks); otherwise the ticket is escalated
  with the worker's `cause`, `fix` and the rejection reason, and no @change is created.
  `LeafOutcome::proposal_error` keeps the parse error. The worker prompt spells out the card-diff
  format and says to leave `proposal` empty when the card is right but `api/` is stale.
- Tests: refused code diff corrected in the same run, missing proposal, a diff that changes no
  card; the happy path (valid KSL diff → pending @change) is unchanged.

## Addition — invalid UTF-8 never aborts a run
- `shorten`/`clip` and the read_file cap cut text at a byte count and could split a code point;
  the broken string reached `nlohmann::json::dump` in the LLM request (the orchestrator's
  "recent tickets" context) and aborted `karkas ticket run` (`type_error.316`).
- `core::truncate_utf8` cuts on a code-point boundary; `shorten`, `clip` and the read_file cap
  use it. LLM request bodies (Anthropic, OpenAI-compatible) and run journal lines are serialized
  with `error_handler_t::replace`: invalid UTF-8 from any source (a file in another encoding, a
  model's output) becomes U+FFFD instead of an exception.
- Tests: truncate_utf8 with 1–4-byte code points against a UTF-8 validator; both providers
  serialize a request with a broken byte.

## Not verified in this environment
- Real model calls: `karkas llm ping`, cache_read growth, "idea → working wavkit" (stage 7),
  the benchmark runs (stage 10) — they need ANTHROPIC_API_KEY and spend money.
- MCP Inspector and `claude mcp add karkas -- karkas mcp --project <dir>` (stage 3) — manual.
- The Graphviz engine — Graphviz is not installed (docs/adr/0002).
- karkas-gui was checked under Xvfb with screenshots; interactive use on Wayland is manual.

## Addition — report validates a proposal like propose_change
- Seen on T-0007 (flappy-karkas): a worker sent `~ @block x` then `~ purpose ...`; `report` only parsed it,
  the descent rejected it later ("'~' selects a record"), no @change was created and the ticket escalated
  after a full run. `check_proposal` (changes.cpp) is the dry run of `propose_change`; `report` now refuses
  any proposal that would not become a @change (the model corrects it in the same run) with the line-change
  syntax (`- old` then `+ new`).
- worker.txt: states the diff syntax, allows reporting needs_contract_change without build()/test() when the
  contract change is already clear; ksl_change_example.txt shows a line change.

## Addition — agents see the outcomes of earlier descents; no circles (docs/adr/0020)
- Found by a DeepSeek-only test on flappy-karkas (report: flappy-karkas/karkas-deepseek-test-2026-11-12).
- Path views: own decisions keep suspects and fold repeats (`repeats=N`); root and group views end
  with the earlier descents (`tried ...` with the cause) and the last result.
- Descent: answered blocks are not sent the ticket again in one run; needs_contract_change without a
  card diff goes up to the orchestrator (new tool `escalate`); feature leaves return to the
  orchestrator until it closes; new worker status `needs_tester` hands a contract-test flaw to the
  tester; the orchestrator's proposal is checked like a worker's.
- Re-runs: results carry `state`; `ticket run` refuses (no model started) while a change waits or when
  nothing changed since a blocking result; `--force`; `ticket close`.
- api/ in tickets: values of a frozen api may change (re-frozen); an api unfrozen by an approved change
  is updated by the worker; the architect sees the current api/ and keeps its style.
- Models: `[routing] escalate`, `[effort]` per role, `reasoning_effort` and `reasoning_content` in the
  OpenAI-compatible provider, tester tier via tier_for, probes tool only with data.
- Tests: path views (core), api_shape and api access (sandbox), 13 engine scenarios (feature over two
  leaves, needs_tester, no re-dispatch after not_here, blocked re-run, pending change, escalation
  chain, unfrozen and frozen api, orchestrator proposal check, ask cut, probes/journal, effort),
  provider reasoning/effort, config parsing. 259/259 green.

## Addition — GUI: panels over the schema, live feed, ghost of a change, faster canvas (docs/adr/0021)

- Layout: the schema covers the work area; the side bar, inspector and bottom panel lie over it
  and are resized at their inner border; no docking; the chat floats on top; fit to view uses the
  free part. Windows menu hides/shows every panel and bottom tab.
- Chat: browser-like selection of every text (drag over messages, double/triple click, Shift,
  Ctrl+A/C, menu); Live tab shows every step of any agent run (also from a terminal); Auto mode
  (`[agents] auto_approve`); proposed changes: show on schema (ghost), edit, approve, reject.
- Changes panel: rows no longer move under the mouse; hide works; selecting a change opens its
  level and draws new/removed blocks, ports and links.
- Canvas: lines attach on the facing side, socket shape per link kind, direction chevrons;
  per-model caches + level of detail: "All levels" of blobby 52–62 ms → 17–19 ms per frame (debug).
- Cursors from the desktop theme (theme names resolved by Name=); symbol glyph ranges; times and
  costs in tickets, runs and agents; tickets show titles first.
- Tests: 272/272 (`ctest --preset dev`; `index/perf` is timing-sensitive under `-j8`, passes alone).

## Addition — lines can be bent by hand (docs/adr/0022)

- Hover a line: a "+" in the middle of each piece (drag it to bend the line there) and its bend
  points (drag to move, double click to remove); line menu "Straighten the line", background menu
  "Straighten every line of this level". Bends follow the blocks (kept relative to the two blocks'
  centers) and are saved in `.karkas/bends.json`; a bent line leaves its blocks on the side facing
  its bends and passes under blocks. "All levels" of blobby stays ~19 ms per frame (debug).

## Addition — zoomed out, blocks are cards with their names (docs/adr/0023)

- Below ~8 px of text on screen a block shows only its name, large and centered, on its color;
  zooming in brings back icon, status, purpose and ports. Pins keep their places (lines do not
  move); sharp large names from a 28 px raster of the medium font. Tests 272/272; "All levels" of
  blobby ~18 ms per frame (debug).

## Addition — agents through MCP: the same agents, an MCP client as their model (docs/adr/0024)

- `[agents] mode = "api" | "mcp"` (`karkas mode [api|mcp] [--fit]`, the GUI switch in the chat,
  the status bar and Settings → Models). In mode mcp the engine's turns go to `.karkas/mcp/turns/`
  and Claude Code answers them through kk_agent_next / kk_agent_act; kk_task / kk_debug /
  kk_ticket_run start tickets. Same prompts, tools, sandbox, checks, escalation, journals.
- Per-mode model maps: [levels]/[roles]/[blocks]/escalate for api, [mcp.*] for mcp (Claude tiers
  = Claude Code subagents); `--fit` / "Fit to the API models" sets the MCP maps from the API ones
  by strength. flappy-karkas: mode api, MCP maps fitted (0 strong, 1 cheap, 2 strong).
- Tests 279/279; `karkas mcp` checked over stdio with a scripted client.

## Addition — agents see why they fail, a client never waits on itself (docs/adr/0025)

- From flappy-karkas T-0013 (mode mcp) and the test-free-AI logs (OpenCode + DeepSeek, $0.48):
  `.gitkeep` counted as a C++ source broke the configure of the whole project after C-0004
  (`add_executable` with no sources); CMake errors lost their message; sandbox refusals named
  nothing readable (42 of 50 integration-tester steps were errors); the entry block had no test
  program (T-0003: 75 steps of probes); `karkas approve` in the client's own shell waited on
  that client.
- Fixed: exact extensions and `if()` guards in the generated CMake, entry unit tests (impl/
  without main.cpp); CMake message lines in the build summary; sandbox and tool messages that
  list what is readable / what is there; build hints for errors in others' files and for "tests
  none found"; doctest named in the worker prompt; kk_implement and the "run it in the
  background" notice in mode mcp; kk_agent_next(run, after) gives only what is new; stopped
  results carry `state`; D04 E vs W wording; the tester adds contract tests for a feature's new
  invariants of a leaf; two proposed changes stay two lines of the path view.
- Tests 287/287 (`index/perf` timing-sensitive under `-j8`, passes alone).

## Addition — flappy-karkas T-0014 through MCP: five more fixes (docs/adr/0025, addendum)

- Feature "the pace rises with the score, the HUD shows ×1.10" over config, rules.round, view.hud,
  served through `karkas mcp` (orchestrator, workers and testers of tier strong by this session, cheap
  by karkas-cheap subagents): done, `kk_check` 0/0, all tests green, contract tests for the four new
  invariants, the contract autopilot made fit for the faster world.
- Fixed on the way: standalone tests with their own main() are programs of their own; the api note
  allows new constants; `needs_tester` in a feature goes back to the orchestrator and keeps the
  worker's files; `--force` reopens a closed ticket (kk_ticket_run says so first); read_file
  offset/limit keeps indentation.
- Cost (client model of T-0013): T-0013 $1.15–1.40, T-0014 $1.95–2.42, of which ~$0.5 came from the
  two engine defects and one extra card change; 86 % of the reading were whole turns of new runs.
- Tests 289/289.

## Addition — fewer and cheaper runs per ticket (docs/adr/0026)

- Plans: the orchestrator of a feature gives `next` with dispatch / propose_change; the blocks run one
  after another and the ticket closes after the last (back to the orchestrator only on a deviation or a
  block of the approved change nobody sent); a plan waiting for a human goes on after the approval.
- Auto in the worker's run: a worker's card diff is approved by its report and the worker goes on.
- Mechanical edits on approval: `+ const <name> <type> <value> // note` lines are written into api/;
  new fn are declared when the header's style and the types allow it.
- Optional `[agents] review_changes`: the leaves of an orchestrator's change say whether their card is
  enough before it is approved.
- Cheaper turns: role prompts without the block name (one cached prefix per role), the KSL reference as
  a tool, neighbor headers as the declarations the block uses, unit tests as a list, the last result per
  block; in mode mcp `kk_agent_next(seen=[...])` leaves out the system prompt, tools and unchanged
  context of a role the client served.
- Routing: [levels] pick the deciding roles only; leaf work by [roles] and task size
  (`[routing] levels_for = "all"` for the old pinning).
- Measurement: MCP traffic per turn (`.karkas/mcp/traffic`) → estimated tokens and cost in the journals
  and the ticket; `karkas stats [ticket]`.
- Test infrastructure: a test that runs no case fails (';' in TEST_CASE names had hidden nine tests).
- Measured on flappy T-0015 (same scope as T-0014): ≈ $0.31–0.34 for the client (T-0014: $1.95–2.42;
  T-0013 done directly: $0.26–0.40); 8 runs, 2 orchestrator decisions, all leaf work on the cheap tier.
  A ticket's tester escalates its tier on failure; act-delivered turns are counted in the traffic.
- Tests 294 (`index/perf` timing-sensitive under `-j8`, passes alone).

## Addition — agents work inside imported blocks (docs/adr/0027)

- From Endless Sky (imported, ~500 files): T-0001 "low-fuel warning with a preference" through
  kk_task in mode mcp was escalated before any worker ran ("agents do not edit imported blocks yet").
- Sandbox of an imported block: paths from the project root; reads its files, the headers of linked
  blocks and of its users, unowned non-code files (not hidden, not build/, .karkas/, blocks/); writes
  only the files of its card. grep over "." searches its files and those headers; list_dir lists only
  what is readable. An approved card change rebuilds the sandbox in the same run.
- Headers: `ApiAccess::Imported` — the public part is the contract (`header_contract_kept`: textual
  scanner with scopes and access labels; private members, inline bodies, initial values, comments,
  new includes and public constants are free). On the headers of Endless Sky: a public method added
  is caught in 192/192 headers, private members pass in 166/166, the header edits of methods A and B
  pass. A frozen block is re-frozen after such an edit.
- Checks: `[project] build_command` (the project's own build; Karkas configures nothing), compiler
  warnings of the worker's own files after build()/test(); the tester never runs on imported blocks,
  their new invariants are reported as checked by the project's own tests.
- Data files: `files` may list non-code files (owned like code, skipped by the index and analyzer).
- Worker: prompt `worker_imported.txt`; context with the listed files (small whole, big by size) and
  the declarations of linked headers the block uses — big classes as head, labels and the used public
  members (the most called blocks first).
- Found on the way, not fixed (bugs.txt 7, 8, 9): ~100 s index updates on Endless Sky; a misleading
  "strongest tier failed" note for a worker that never ran; spawning the engine after a rebuild.
- Endless Sky T-0001 again (`ticket run --force`, mode mcp, every turn served by one Opus session):
  closed done. The orchestrator planned data.settings.preferences → flight.engine →
  ui.menus.preferences in one decision; three workers did their blocks in 3, 3 and 5 steps, each
  done at the first attempt; the settings screen's worker took data/_ui/tooltips.txt into its card
  (C-0001, approved in its run) and wrote the tooltip. 6 files, +28 lines; the changed sources
  recompile without warnings (-Wall); `karkas check` 0 errors (the 46 warnings were there before).
  Turn traffic of the run ≈ 296 K characters (the three worker turns ~83–90 K each).
- Tests 305.

## Addition — faster and cheaper tickets on a big imported project (docs/adr/0028)

- Measured on Endless Sky round 2 (C: 24 min, $0.66; the models worked ~3 min): index updates ~10 min,
  builds ~9 min, the coordinating Opus session $0.63 (61% cache writes of the orchestrator's big views).
- Index: links computed once per update (allowed_api_blocks, block_test_hash, ordered_children), D09 by a
  name → owners map, includes tried only against roots that hold files: 90 s → 5 s per update.
- Orchestrator: the 8 blocks `locate` finds for the ticket's words in its first decision; compact views of
  big groups (grouped internal calls, the 20 heaviest external pairs) and of neighbors in L2 views.
- Workers of imported blocks: neighbor headers with their own 20 KB budget, only with used declarations;
  build() and the check after the report compile the card's sources by compile_commands.json with
  -fsyntax-only; the full build and tests run once after the last block; a failing full build goes back
  to the block whose file the error names (twice at most).
- Coordinator: the MCP instructions say to wait with kk_agent_next(wait_s=300) and not to look up
  kk_changes under auto_approve; `[mcp.roles] orchestrator = "medium"` with the session on Sonnet.
- Endless Sky round 2 again (C2: Sonnet coordinator and orchestrator, Haiku workers): closed done in
  10.1 min and $0.23 (Sonnet $0.21, Haiku $0.02) against C 23.9 min / $0.66, A 13.4 min / $0.41, B 14.8 min
  / $0.63. Orchestrator: 22 s and 12.6K input tokens (was ~3.5 min, 53.6K); index updates 3-6 s; workers
  53 s and 45 s; one full build ~6 min. The Sonnet orchestrator wrote the new fn into a note only, so the
  panel's worker proposed the missing card lines itself (C-0002, approved in its run).
- The same on Opus (C2-opus: session and orchestrator strong): 8.4 min and $0.54 (Opus $0.52, Haiku
  $0.02); the orchestrator decided in 17 s on 13.4K tokens with the complete change (fn, call, notes),
  workers 54 s and 30 s, full build ~4.3 min. The coordinating session's own context, mostly 1-hour cache
  writes, is now the price; the medium tier halves it.
- Checked in the running game (a test plugin in the game's test mode): C2 and C2-opus count, save, load and
  show; B's round-2 code (method B, Karkas as the map) compiles but never counts (it reads event.Actor(),
  which the game leaves empty for destroyed ships).
- Found: kk_agent_next(list) waits out wait_s after the ticket ended; coordinators run `karkas approve
  api` from the ticket's note (bugs.txt 10, 11).
- Tests 308.

## Addition — cheaper, faster and surer tickets (docs/adr/0029)

- Endless Sky after ADR 0028: the coordinating Claude Code session was 90-96% of a ticket's money, the release
  build with LTO most of its time, idle waiting and wrap-up after the ticket ~2 min; method B's feature
  compiled and never worked, and nothing in Karkas would have caught it.
- `[agents] launch = "claude"` (RunLauncher): in mode mcp the engine serves its runs itself, one headless
  Claude Code per run on the claude.ai login (no API key in its environment), the model of the run's tier,
  a three-sentence system prompt, only kk_agent_next / kk_agent_act (`karkas mcp --only-agent`), started
  outside the project; costs in .karkas/mcp/launch/costs.jsonl; `karkas bench --method C --auth subscription`.
- The end of a ticket: kk_agent_next(list) returns when the tickets have ended, with their result; auto_approve
  freezes the api it approved; the instructions say only the report comes after; self_executable() survives a
  rebuild (bugs.txt 9-11 fixed).
- Behaviour tests of imported features: `[test] dir`, `guide`, `command`; a tester writes one test in the
  project's framework after the last block, KK_TEST_FILES names it for the test command, a failure goes back
  to the orchestrator. Endless Sky: tests/karkas/run.sh runs a test plugin headlessly and checks
  `# expect-save` lines of the pilot file.
- Orchestrator: a fn named only in a note sets the change aside (no model); after a decision that came back
  the next one is a tier higher; review_changes on by itself below the strongest tier.
- Views: a card with more than 24 call lines shows one line (PlayerInfo's L2 view 29.7K -> 13.2K characters);
  an imported worker gets the linked declarations of the functions its task names; D04 checks return types.
- Index: tickets, changes, probes and run journals refresh only their tables; `karkas check` reads the
  issues of the index (Endless Sky 4.9 s -> 0.4 s, the same 46 warnings); facts keyed by the analyzer's
  build; drift.col; SQLite waits 30 s; logging calls are no D09; kDbSchemaVersion 2 (its rebuild path fixed).
- `[project] verify_command`: a quicker build checks the agents' work (a debug build; the game's debug
  binary runs its tests ~8x slower).
- Tests: `slow` label for the four reference builds, `ctest --preset dev-fast`; ccache for their builds.
- Measured on Endless Sky, method C3 (orchestrator Opus, workers Haiku, behaviour tester Sonnet), four runs,
  each fixing what the one before showed: the behaviour test caught method B's `event.Actor()` bug every time
  a Haiku worker made it; a failing test may send a done block again, a tier up (medium, then strong), with
  the orchestrator's cause in why; run 3 closed done and works in the game (1 -> 2, $1.15); run 4 works but
  escalated: the tester's test waited for a kill its scenario cannot give, and the fix worker's needs_tester
  went to a contract tester (now to the behaviour tester, bugs.txt 16). The subscription's usage limit no
  longer fails a run or raises its tier: the launcher pauses, the turns wait (bugs.txt 15). Method B on this
  Karkas: 2.3 min without compiling (was 8.6), the same broken counter.
- Tests: 329 (dev-fast 325 in 25 s, slow 4 in 227 s).

## ADR 0030 — an imported project's build file, failed full builds (2026-11-20)

- A block's new code file reaches the imported project's own build: after the worker's done Karkas adds it to the
  CMakeLists.txt that names the files of its folder (`agents/build_files`: sorted, one per line or inline, headers
  only where listed, globs left alone). Endless Sky's round 3 had escalated on the link of a new panel class.
- A linker error names the block of its symbol (`undefined reference to 'A::f'` -> the card with A.cpp/A.h); a
  full build no error of which names a block goes to the orchestrator once with its errors, not to the human.
- A fix worker's not_here that names the behaviour test's file goes to the behaviour tester (bugs.txt 17); the
  model of a launched run whose safeguards refuse it moves a tier up (bugs.txt 18).
- A new block with code in an imported project gets its files named as the project names its files
  (bugs.txt 20).
- Tests: 341.

## ADR 0031 — the sessions' own cost, a done that changed something (2026-11-20)

- A run served by a launched Claude Code session costs what the session reported (costs.jsonl): runs index
  (schema 3), `karkas cost`, the GUI and the ticket's cost line; round 3 run 3 said $0.19, its sessions $1.08.
- The estimate for other MCP clients models the prompt cache (1-hour writes, reads, thinking): 0.81-1.13 of the
  real cost on four runs (was 0.2-0.3); `karkas cost` prices 1-hour cache writes at 2x; Sonnet's cache read $0.10.
- A worker's done with no file of its block changed goes to the orchestrator (bugs.txt 14); a planned block's
  not_here/needs_info too, not up the tree (bugs.txt 13); a session reads only its own part of the run log.

## GUI addition — tiles, floating tiles, tiles as windows of the desktop (docs/adr/0032)

- The panels are tiles of an ImGui dockspace over the schema (its empty central part lets the mouse
  through; the schema keeps the whole work area): side bar, inspector, each bottom tab and the chat.
  A tile is docked (dragged by its tab to any edge, tabbed with others), floating inside the window,
  or a window of the desktop with the window manager's decoration and a task bar entry; chosen by
  drag, the tab's context menu, the header button or Windows → Tiles and windows (also Reset).
  The chat docks as its own tile under the inspector.
- Wayland (the user's Hyprland): virtual positions for the windows of the desktop, one monitor per
  window (popups stay inside their window), floating windows kept inside the main window
  (viewports.cpp). X11 keeps ImGui's behaviour. App id "karkas" for desktop rules.
- Layout kept in ~/.config/karkas/gui_layout.ini, tiles sent out in gui.json; `--layout FILE` for
  checks; `KARKAS_GUI_LIST_WINDOWS=1`, `KARKAS_GUI_VIRTUAL_WINDOWS=1`, `KARKAS_GUI_WINDOWS=0`.
- Checked under Xvfb (`env -u WAYLAND_DISPLAY`): default layout, chat docked, chat as a window of the
  desktop (its screen captured), drag clamp, layout restored after a restart. Tests 341.

## GUI addition — editing cards, guarantees and tickets in place (docs/adr/0033)

- Inspector: "Edit" turns the card into KSL text; "Check and save" → `agents::op_replace_card` (parse,
  same id, the lines it removes and adds) → the KSL diff preview → checks → undo. "Edit guarantees":
  the inv lines one by one (`agents::op_set_invariants`), for leaves and shared blocks.
- Tickets tile: "Edit" the whole ticket; `core::TicketStore::edit_by_human` parses it, keeps its id,
  refuses while an agent holds its lock; the append-only rule still binds the agents.
- Tests 344; checked under Xvfb (card edited and applied, ticket fact added and saved).

## Addition — chat scope: whole project, one block, one ticket (docs/adr/0034)

- Ticket field `scope`; `karkas task|debug --block <id>`: the first run starts at the block (no
  orchestrator decision), the orchestrator later dispatches and plans only inside the scope.
- `karkas ticket run <id> --note "..."`: the human's message becomes a fact `human: ...`, the ticket
  runs again (a closed one reopens).
- GUI chat: "Request:" whole project / block / ticket, following the last selection, with a line
  saying what happens; inspector "Chat" button, ticket menu "Write about this ticket in the chat".
- Tests 349 (scope_test.cpp, chat commands per mode).

## Addition — prototype mode (docs/adr/0035)

- The human sketches ghost blocks and dependencies on a level (violet, dashed), writes the idea and
  approves; `karkas design|expand --sketch` (or a task for a level that has blocks) builds from both.
- The architect keeps the sketch's blocks and dependencies — report(done) is refused until it does or
  explains each gap — and offers better variants of critical places with propose_alternative, stored as
  changes C-NNNN to approve or reject on the schema.
- After the design the schema is checked against the sketch (kept / pending / missing), realized blocks
  take the places they were drawn at, the rest stay ghosts; "Send again" sends only what is missing.
- Tests 356; checked under Xvfb (drawing, dialog, dragged dependency, approval command, the comparison).

## Addition — MCP: block scope, ticket messages, the prototype (docs/adr/0036)

- kk_task / kk_debug `block`, kk_ticket_run `note`, kk_prototype(view | set | send): a client limits a
  request to a block, passes the user's message about a ticket, writes a prototype from the user's words
  (the user approves it in karkas-gui) and sends it when asked.
- `plan_prototype_send` is shared by karkas-gui and MCP; a design marks the sketch sent only when it ends;
  karkas-gui re-reads the sketch when the engine writes it.
- Tests 359; `karkas mcp` checked end to end on copies (no API key: the runs start and fail on the key).

## Fix — a crash after a restart: NaN column weights in gui_layout.ini (docs/adr/0032, amendment)

- karkas-gui aborted on Endless Sky when a column of the agents table was resized: ImGui had saved
  `Weight=-nan` for a proportional table laid out without room. Columns of the resizable tables get
  initial weights; NaN/inf values are dropped from the layout file on load and save. Reproduced with the
  user's file (old build aborts, fixed passes); test of the cleaning. Tests 360.

## Addition — build and run: a green triangle for the project's program (docs/adr/0037)

- `karkas run [--no-build] [--show] [-- args...]`: builds the project (its own `build_command`, else
  Karkas's configure + build; output streamed, the build lock waited for) and replaces itself with the
  program — `[project] run_command` (by sh from the project root) or the entry block's program
  `<build_dir>/<project name>`; secret-looking variables removed. Without a known program it builds,
  then names the programs of the build folder and the karkas.toml line.
- karkas-gui: a green triangle and a stop square at the right of the menu bar, a Run menu (F5, Ctrl+F5,
  Shift+F5), a Run tab (bottom tile): the state and exit code, the program and an editor of run_command
  with the build folder's programs, the build's and the program's output (colored), an input line for
  the program. The run is `karkas run` in a pseudo-terminal of its own (line by line output, stdin);
  Stop ends the process group, SIGKILL after 3 s; closing the GUI ends the program.
- The generated CMake writes kk_doctest_main.cpp with file(CONFIGURE): an unchanged wavkit no longer
  relinks every test program at each build (8 s → 0.7 s); wavkit fixture regenerated.
- Checked under Xvfb (wavkit, a project with its own build, input to a program, an older layout); tests 375.

## GUI addition — nothing selected is the block you are in (docs/adr/0034, amendment)

- A click on the empty place of the schema selects the block it lies in: an opened-in-place group around
  it, else the group of the level shown, at the top the project (the inspector's overview, the chat's
  "whole project"). Entering a level selects its group; a vanished selection falls back to it.
- Fixed: a block selected on the canvas took the selection back from a click in the tree.

## Addition — notes mode: text notes in topics, [[links]], two workspaces (docs/adr/0038)

- project.ksl `lang notes`: topics (groups) and notes (leaves) whose text is `note.txt` in the block folder or
  a listed file; `[[name]]` in a text (by id, title or last id segment, case-insensitive) is a `ref` link of
  the schema; checks E10 (kinds), W08 (a link naming no note or several); no checks or drift of code; the
  index notices a changed text.
- `karkas init` makes a notes project of a folder of .txt files (or `--notes`) with cards for the notes
  already there (files stay in place, folders become topics); `files` takes quoted paths.
- karkas-gui: "Programming | Notes" in the Karkas menu, each with its last and recent projects; the project's
  kind sets the mode. Notes by their titles with their first lines on the schema, edited in tabs (saved
  after a pause, Ctrl+S, on closing), lines drawn → `[[title]]`, rename with the links, remove with undo,
  inspector with text, links and backlinks, search in texts; run, build, agents and chat hidden.
- Not done: agents for notes (next stage), word wrap while editing (ImGui 1.91.9 has none).
- Tests 380; checked under Xvfb (both modes, a folder of notes, editing, links drawn, rename, remove/undo).

## Addition — agents for notes: the notes assistant, AI proposals, mentions without a link (docs/adr/0039)

- Without a model: mentions without a link (a note names another note's title in plain words), listed in the
  inspector and linked in one click.
- `Engine::notes` / `karkas notes "<request>" [--block id]`: one assistant run ([roles] notes, medium) over the
  overview of the notes with tools to read, search, find mentions and propose: a note's new text, a new note, a
  new topic. Its edits are a proposal N-NNNN, applied all or nothing when approved (refused when a note changed
  since), at once with auto_approve; `karkas proposal list | show | approve | reject`. `task` in a notes project
  goes to the assistant (and so MCP kk_task).
- karkas-gui: the chat is the "Notes assistant" in a notes project; answers carry Show / Approve / Reject; the
  side bar's "AI proposals" shows each with its diff; the inspector has Ask and the mentions.
- Not verified here: a real model run (no API key). Tests 386; checked under Xvfb with a prepared proposal.

## Addition — Markdown notes: note.md, [text](file.md) links, rendered and highlighted (docs/adr/0040)

- kk_core: a Markdown parser of its own (`kk::core::md`: blocks, inline marks, links with offsets, plain lines),
  no new dependency; a line break stays a line break.
- Notes: a new note is note.md (note.txt kept where it is); in a Markdown note `[text](file.md)` links the note of
  that file (W08 when there is none); removing a line on the schema makes such links text; init and import take
  .md / .markdown (README and the like alone are no notes); the assistant knows a note's format.
- karkas-gui: a Markdown note rendered in the inspector and in its tab (Text | Both | Rendered), links to notes,
  web addresses and files, a double click edits that line; Markdown colored in the editor; the schema shows a
  note's first lines without marks. Fixed: a saved note no longer grows a blank last line.
- Not done: text selection in the rendered view, images, anchors, the inner lines of a fenced block colored.
- Tests 411; checked under Xvfb (inspector, the three views, a link followed, double click to edit, new note.md).

## Addition — images in Markdown notes: shown, dropped, pasted (docs/adr/0041)

- kk_core: `![alt|300](src)` sizes, Obsidian `![[file.png|300]]` embeds of images (not links), `md::images`;
  `MediaFinder` (relative to the note, from the root, embeds also by name nearest to the note); the loader's
  `Block::media` and W09 for an image whose file is not there. URLs are never fetched.
- New dependency: stb_image (public domain, pinned; PNG, JPEG, GIF, BMP only), system header first.
- karkas-gui: images drawn in the inspector and the note's views (own size or `|300`, never wider than the
  text; placeholder while decoding; a warning sign for a missing or unsupported file; a click opens it),
  decoded on a thread, seen again when the file changes; files dropped on the window go into the open note
  (copied into images/ or files/ next to it when they come from outside); Ctrl+V with an image saves
  images/paste-<time>.png (wl-paste or xclip) and links it.
- Not done: undo of an inserted link, drops on desktop-window tiles, animated GIF, WebP/SVG.
- Tests 417; checked under Xvfb (PNG/JPEG/embed, warnings, a file dropped, an image pasted from the clipboard).

## Addition — "Arrange": a better layered layout, lines routed orthogonally on tracks (docs/adr/0042)

- kk_layout: the built-in engine improved — pairs linked both ways as one edge, the greedy cycle order of Eades,
  Lin and Smyth, ranks pulled to shorten lines, long lines concentrated into trunks, median sweeps with
  transposition (crossings by a Fenwick tree), heights by weighted isotonic regression with attach points, long
  lines straight, connected parts on shelves and single blocks in rows; every edge gets an orthogonal route on
  tracks of its own in the gaps between ranks. Cached layouts carry the engine's version.
- karkas-gui: "Arrange" on the schema's toolbar (both modes) and its menu lays the level out, saves the positions
  and draws every line on its route with right angles and rounded corners; one step back; a line whose corners
  lose their right angles (a block moved alone) becomes a smooth curve.
- Not done: sockets spread along a block side; routes kept up to date when blocks move (Arrange again).
- Tests 422; checked under Xvfb (wavkit top level and dsp, a dense notes project, undo, a block moved after).

## GUI addition — right angles, a tool bar that fits, the schema alone (docs/adr/0043)

- "Right angles" (tool bar, View, background menu): every line drawn with level and upright pieces and rounded
  corners, through its bends too; "+" handles on the pieces.
- The schema's tool bar fits its panel: texts go (into tooltips) when they do not fit, rows wrap when icons do
  not; panel titles shorten; the window keeps at least 600×420.
- "Schema only" (F11): side bar, inspector, bottom panel and bars hidden, brought back as they were.
- "Arrange" leaves wider gaps: parallel lines 30 px, tracks 20 px.
- karkas-gui `--size WxH`, script `key f11`. Tests 422; checked under Xvfb.

## GUI addition — the "all levels" view routes its lines, wraps long chains (docs/adr/0044)

- kk_layout `route_around`: orthogonal lines around the blocks of a fixed picture (Hanan grid, shortest paths
  with costs for turns, frame borders and shared pieces, then pieces on one line spread apart).
- karkas-gui: in "All levels" and groups opened in place the bends of levels are not applied, lines are routed
  around the blocks between side sockets; a group's layout much wider than high is wrapped into rows.
- Tests 426; checked under Xvfb (wavkit, a dense notes project).

## GUI addition — locked and free mouse on the schema (docs/adr/0045)

- A padlock toggle on the schema's tool bar (both modes), View menu, background menu, Ctrl+L; saved in gui.json.
- Locked: move around, open levels, select, look (tooltips, open text/code); no dragging, resizing, linking,
  bending, deleting or editing items in menus and tool bar. Free: as before.
- Tests 426; checked under Xvfb (wavkit, notes project).

## Packages for Linux and Windows; the Windows port (docs/adr/0046)

- Icon of the application (packaging/icons: PNG 16…512, .ico), in karkas-gui's window, the .desktop entry and
  the .exe files.
- Target `packages`, workflows `package-linux` (tar.gz) and `package-windows` (zip): `karkas-gui` (the window and
  the CLI it runs) and `karkas-cli`. Linux: static third-party and C++ runtime, glibc 2.38+, install.sh into
  ~/.local with a menu entry.
- Windows: cross build with MinGW-w64 (presets `windows`, `package-windows`), SQLite and libcurl (Schannel) from
  pinned sources, static .exe with icon, version and a UTF-8 manifest; checked under wine.
- kk/core/platform.hpp and kk/core/win_process.hpp; Windows branches for child processes (chat, Run tab, launcher,
  MCP engines, karkas run/gui), the file watcher (ReadDirectoryChangesW per folder), clipboard images, folders.
- Tests: Linux 428; under wine core, layout, llm, metrics, mcp, runner, gui all pass (see the ADR for the rest).

## GitHub: README, media, release v0.1.0

- README.md (English) and README.ru.md, screenshots and a demo (docs/media), .gitignore; LICENSE (AGPL-3.0, from
  the repository on GitHub) in both packages.
- karkas-gui for recorded demos: `--show` (the check's window shown, the scripted pointer drawn), `--record out|-`
  (every frame of the script as raw RGB, the interface's clock 1/25 s per frame, for ffmpeg), `--max-seconds`,
  and `glide X Y N` in scripts (the pointer moves there over N frames).

## Fixes after a check of the v0.1.0 package on another machine

- doctest.h is carried in the binary (docs/adr/0047): v0.1.0 passed the build machine's doctest folder
  (`-DKARKAS_DOCTEST_DIR=/home/tfx/...`) to every configure, so `karkas test`, testers and `implement` failed
  elsewhere. Now the build tree's folder only in developer builds when it exists, else the embedded copy written
  to `<data_home>/karkas/doctest-2.4.12`; the generated CMake ignores a folder without doctest.h.
- Import left E03 at once (leveldb: `db.builder` called, its card never loaded): every walker took any folder
  whose name starts with "build" for a build tree, so blocks/db/builder was skipped. One rule now,
  `core::is_build_dir_name` / `is_build_dir` (build, build-*, build_*, build.*, build64, buildRelease; not builder;
  never a folder with a block.ksl), in the loader, import, the analyzer, init, notes, the watcher, bench and brief.
  leveldb: 101 blocks, 0 errors.
- Import leaves test programs next to the code (foo_test.cc, foo_unittest.cc, test_foo.cpp, FooTest.cpp) to the
  project's own suite like test folders, pairs a lone source with a header only when names match with their class
  (CacheTest::Insert is not SkipList::Insert), and the D06 check of an imported project does not call skipped test
  or vendored code orphans (docs/adr/0048). leveldb: 71 blocks (was 101), 31 test programs left out, 0 errors.
- Tests 433.

## Release v0.1.1

- Version 0.1.1: the fixes above (doctest carried in the binary, builder folders, import of tests), packages for
  Linux and Windows rebuilt; README links point to v0.1.1.

## Nightly — HSGM measurements (docs/adr/0049)

- `kk::hsgm` and `karkas hsgm [diag|views|propagation|consistency|width]` (no argument: a summary): read-only
  measurements of a code project from its index; every output ends with its assumptions. diag — group testing
  over the suites (items are blocks and links; classes, k-disjunctness, COMP/DD over fresh results); views —
  precision of lifted views and false cycles; propagation — visibility matrix (MacCormack et al. 2012);
  consistency — forms of a leaf and what to regenerate; width — the tree width that minimizes the navigator's
  cost, fitted on navigator runs.
- wavkit (recorded state of the view tests):
  `diag blocks alone 11/13, links alone 0/8 (3 in classes, 5 undetectable), k 0`;
  `views level 0 precision 9/12, false cycles 1` (io -> stream -> dsp -> mix -> io exists only in the view);
  `propagation transitive 0.32, direct 0.21, self 0.08`; `consistency 1 of 10 disagree` (stream.ring t-i);
  `width not enough data: 0 runs, 0 widths`.
- Karkas itself: `diag blocks alone 11/12, links alone 0/19 (0 in classes, 19 undetectable), k 2`;
  `views level 0 precision 1/1, false cycles 0`; `propagation transitive 0.28, direct 0.26, self 0.08`;
  `consistency 10 of 11 disagree` (the libraries' tests are not contract tests named after their inv, D08;
  D04 on `Result<T>` against `kk::Result<T>`); `width not enough data: 0 runs, 0 widths`.
- The formatters are `to_text(...)`: a free `format(...)` in a library made the D09 heuristic take every
  `fmt::format` call in the repository for a call into it (645 warnings).
- Found in wavkit while checking the model: `mix` adds tracks frame by frame and the composition root opens
  the writer at the sample rate of the last track read; no card states that all tracks share one rate, and
  no test covers it (left as it is: a reference project).
- Fixes from the final review of the branch: a lifted cycle is real when any of its nodes holds a real cycle
  between blocks (it looked only at the first node); an integration outcome counts only when no block under
  its group changed since (a group's freshness hash does not see its blocks); a failed suite that no item
  explains is listed as unexplained; a vacuous k is printed as vacuous; imported leaves and entries are not
  asked for contract tests; the summary points to the assumptions.
- Tests: 36 in kk_hsgm_tests; golden files in tests/golden/hsgm.

## Nightly — known failures carry over between agent sessions (docs/adr/0050)

- `kk_run_tests` (MCP) ends with the failing blocks that already have an open bug ticket (with the ticket)
  and those without one; `karkas test` prints what it printed before. `kk_note_bug` records the block of the
  bug (`block <id>`) and answers with the open tickets of that block instead of creating another;
  `distinct: true` records a different bug of the same block. Deterministic: the block comes from a path
  (folder or listed file, also inside an absolute path), else from the longest block id in the text.
- Measured on s3, method B, sonnet, one run (the author's decision) against the runs of 2026-11-26: cost
  $0.579 (main $0.558 [0.551–0.596]), sessions 2–5 $0.369 (baseline $0.398–0.449), session 1 $0.210
  (baseline $0.109–0.197); notes 6, no repeats (baseline 7–12 per run, 61% repeats); shell
  output that reads only other blocks 24% (baseline 44%); hidden 11/11. Details in the ADR.
- The first attempt of the measurement ran into the subscription's 5-hour limit: every session ended with an
  API error, and `karkas bench run` still reported the run as valid (exit 0, "hidden 1/11"); not counted.
  The bench does not yet mark such runs as failed.
- For reference, the same s3 without Karkas (method A: Claude Code alone on the copy without `.karkas`, cards
  and the MCP server), one run: $0.809 and 1652 s against method B's $0.558–0.595 and 535–1192 s; 37 API calls
  (B 39–45); 208k characters of code read through the shell (B 86–92k), so 140k tokens written to the cache
  (B 88–96k); hidden 11/11 in both. Every session but the first cost more than in B; the first two took ~11
  minutes each (the agent built the project itself and its runs of all tests waited on the hanging ring test).
- Time without build and test runs (from the session logs: the build and test calls while the model is idle are
  taken out): method A 152 s, method B 128–142 s on main, 144–225 s on nightly, 119 s with this ADR; the model
  itself 147 s against 112–137 s. Build and tests are 80–92% of the wall time in every variant, mostly the hanging
  ring test of the injected bug: kk_run_tests stops it at its timeout, while the agent alone ran ctest without one
  and twice waited for the shell's 10-minute limit.
- Fixes from the final review: a path inside a longer one and the files of imported blocks name a block;
  the answer of `kk_note_bug` lists every open ticket of the block; the sections end with "Any of them that
  started failing after your change is yours to fix."; the test of "other kinds are never known" now checks
  a feature and a change that name a block.

## Beta 0.2.0-beta.1 (nightly, pre-release)

- Version 0.2.0 with the pre-release label `-beta.1` (`KARKAS_VERSION_LABEL` in CMakeLists.txt; empty for a
  release): `--version`, the package names and the Windows resource strings carry it, the resource's numeric
  version stays 0.2.0.0.
- Packages for Linux and Windows rebuilt and checked: Linux as 0.1.1 (needs libcurl, libsqlite3 and glibc 2.38+,
  C++ runtime static), `check` and `hsgm` on wavkit; Windows under wine (`--version`, `hsgm`).
- Pre-release v0.2.0-beta.1 on GitHub from nightly (ADR 0049, ADR 0050 and the s3 measurements); v0.1.1 stays
  the latest release.

## ADR 0051 — any language (2026-11-28)

- `kk/core/lang.hpp`: 28 languages as data (extensions, comments, strings, interface files, whether the
  interface lives in headers); `is_code_file` is "a known language", `is_interface_file` / `is_contract_file`
  replace the header checks of the index, import, sandbox, brief and engine.
- `lang` of project.ksl takes several words (`lang cpp bash lua python`); D06, import and init take the code of
  these languages; an empty or unknown `lang` is C/C++ as before. `karkas init` writes the languages it finds,
  most files first, and the C++ build lines only where there is C++.
- `kk/code/lexical.hpp`: facts of every other language without a new dependency — masking by the language's
  syntax (heredocs, Lua long brackets, triple quotes), declarations with scope (braces or indentation),
  parameter counts without the receiver, visibility by the language's rule, imports, calls; shell subcommands
  (`case "$1" in` labels) are public symbols of kind `command`; entries (`__main__`, `static void main`) are
  `main`. `resolve_import` per language (Python, JS/TS, Go, Rust, JVM, Lua, Ruby, PHP, Perl, Haskell, Nim, Dart,
  shell `source`); D01/D02 for imports, D04 for subcommands and unknown parameter counts.
- Import: one leaf per file, a Go package per folder, `index.ts` / `mod.rs` / `__init__.py` named by the folder,
  `any` per parameter; test programs `*.spec.ts`, `*_spec.rb`, `test-*.sh`, `conftest.py`. A data-only imported
  block is `implemented`.
- Agents: a file of a language without headers is the contract other blocks read and keeps its public names
  (`contract_kept`); only C/C++ files go into a CMakeLists.txt or `build()`'s quick compile; a project without
  C++ gets no generated CMake, mocks, probe or skeletons and builds with `build_command` (none: no build step)
  and tests with `[test] command`.
- Not yet: schema-first (native) projects in other languages (api/ contracts and contract tests in the
  language, prompts).

## ADR 0052 — the main session only coordinates; bugs.txt 2, 12, 26, 27, 28 (2026-11-28)

- Mode mcp: kk_task names the ticket's first run and its subagent; the end of a run names the next run of the
  ticket (serve it only if it names you) or that the ticket ended, never the ticket's result
  (`McpTurns::first_run`, `after_run`). The instructions and guides: the main session serves no turn, reads no
  code, hands each run to a new subagent of its tier, one ticket per subagent, one feature per session.
- `claude_agent_mcp.md`: in mode mcp the karkas-<tier> subagents have only kk_agent_next / kk_agent_act (and
  ToolSearch) and a short prompt; `karkas mode` and the GUI's switch rewrite them with the mode.
- bugs.txt 28: the entry block's public names are free (no card change for a new function of a script entry).
- bugs.txt 26: a failing project test of no block goes once to the behaviour tester (update an outdated test,
  or report the regression), not to the worker up the tiers; the imported tester checks behaviour, not a
  source line letter by letter.
- bugs.txt 27 (confirmed): a worker's retry was shown its block's files as they were before the first attempt;
  the context is built again for every retry.
- bugs.txt 12: apps.gui calls libs.llm:waiting; `karkas check` in this repository has no error.
- bugs.txt 2: a test shows a worker's proposal changing a neighbour's card in the same @change.

## ADR 0053, 0054 — removal_impact; karkas check against a base, a GitHub Action (2026-11-28)

- `Index::removal_impact(target, kind, analyzer)`: a dry run of removing a block (with its subtree and files)
  or the links a->b — the schema of the last update is checked with and without it (KSL checks, D01–D09 on the
  cached facts), only the new issues are shown, with the links cut, the code outside that still includes or
  calls the block, open tickets on it and the change diff that removes it. kk_removal_impact (MCP),
  `karkas query removal_impact`, the orchestrator's `removal_impact` (its prompt names it for removals).
- `karkas check --base <ref> [--format markdown] [--fail-on any|new|none]`: `core::compare_issues` (matched
  without lines), `core::compare_schemas` (blocks, card lines, links), `core::check_markdown` (the pull request
  comment with the marker `<!-- karkas-check -->`), `core::check_delta_text`. The base goes into a temporary
  folder through its own GIT_INDEX_FILE.
- `action.yml`: a composite action that installs the release's CLI (or builds it, `version: source`), runs the
  check against the pull request's base, writes the job summary, creates or updates one comment and fails by
  `fail-on` (default `new`). docs/github-action.md.

## Release v0.2.0 (2026-11-28)

- Version 0.2.0 without a pre-release label: the beta (ADR 0049, 0050) and ADR 0051–0054. README links and the
  Action's example point to v0.2.0; the demo video stays attached to v0.1.1.
- Packages rebuilt and checked: Linux (`--version`, glibc 2.38+, libcurl and SQLite as before; `check --base` and
  `query removal_impact` on wavkit), Windows under wine (`--version`, `check`, `query removal_impact`). Tests 514.
- The earlier releases (v0.1.0, v0.1.1, v0.2.0-beta.1) are kept as they are on GitHub.

## Release v0.2.1 (2026-12-10)

- Bug-fix and polish release after field testing v0.2.0:
  - Wayland GLFW popup UAF crash fix, imported tester routing, MCP/DB/HTTP hardening, gitignore cleanup.
  - BUG-01..06: canonicalized relative `#include` paths for D01/D02 isolation checks; `KARKAS_DOCTEST_DIR`
    passed in `karkas test` for offline builds; `karkas edit rename` allowed with empty groups; FTS5 search
    over note file contents in `--notes` mode and `karkas_notes_guide.md`; MCP stdio cleanup of `.lock`,
    `active`, and `turns` on EOF; actual entry block name in `karkas import` warnings.
  - MLANG-01..04: `--lang` option in `karkas init`, multi-language guidance and non-C++ support in `gen skel`,
    `import`, and agent prompts.
  - UX-01..05: automatic `KARKAS_PROBE_DIR` in `run`/`test`, fixed false cycle in `hsgm views`, safe link
    syntax in `query removal_impact`, fixed unified diff direction in `edit`, filtered generated noise in `review`.
- README links and the Action's example point to v0.2.1; Linux and Windows packages rebuilt and checked.

## ADR 0055 — Provider-neutral AI, auto-discovery and one-click API/MCP setup (2026-12-13)

- `libs/llm`: added `IHttpTransport::get()` + `timeout_ms` and `discover.{hpp,cpp}` (provider preset catalog,
  env key detection without reading/storing keys, fast localhost probing for Ollama / LM Studio / llama.cpp /
  vLLM / Jan with live model listing, MCP client detection for Claude Code / Antigravity / Codex / Gemini CLI /
  Cursor / Windsurf / VS Code / OpenCode / Qwen / Goose / generic `.mcp.json`, one-step `apply_api_preset` and
  `connect_mcp_client`, and `check_ai_health`).
- `karkas ai` (`use`, `connect`, `--all`, `--json`, `--no-probe`): discover and connect AI from the CLI.
- `karkas init` & templates: provider-neutral `karkas.toml` / `karkas_notes.toml`, `AGENTS.md` written by
  default, `CLAUDE.md` and `.claude/agents/` only when Claude Code is detected or requested, automatic AI
  configuration from detected providers (or `--ai <id|mcp:client|none>`).
- MCP mode for any client: `[agents] client = "any" | "claude"` (default `"any"`), works with non-Claude
  tiers and even empty `[models.*]`; generalized `RunLauncher` with `custom` (`launch_template`) and
  experimental `codex` / `gemini` presets; `karkas mode --client`.
- `karkas-gui`: consolidated all AI settings exclusively inside **Settings -> AI** with 3 tabs
  (Connections with async discovery & unified API/MCP editor, By levels & blocks supporting `[API]` and `[MCP]`
  tiers per level/block/role, and MCP & launch), removed scattered AI controls outside Settings, read-only AI
  status chip in the status bar, and full Russian translations (`apps/gui/i18n_ai.inc`).



## ADR 0056 — an MCP tier's turns go to its own client; health of the tiers in use (2026-12-14)

- Review of the API / MCP connections and their choice per level, block and role (ADR 0055). The tier's `client` now
  binds its turns: `McpTurn::client` from `ModelTier::bound_client()`; `karkas mcp --client <id>` (written by
  `connect_mcp_client` into every single-client config) or the client's `initialize` (`llm::mcp_client_from_info`)
  says which client a server serves; `McpTurns` and the launcher leave other clients' turns alone; a server whose
  client is unknown serves every turn as before.
- An MCP tier's `model` is optional (the client's own model); the display names written before are no models
  (`llm::mcp_tier_model`), so `launch = "claude"` no longer passes `--model "Claude Code"`; MCP tiers get no subagent.
- Mode api with MCP tiers: the MCP instructions and the answers of kk_task / kk_implement / kk_prototype say which
  runs wait for an MCP client.
- `check_ai_health` checks the tiers in use (roles incl. the workers' routing, levels, blocks, escalation): undefined
  tiers, missing keys, offline local servers, MCP tiers whose client is not connected; all problems in
  `AiHealth::issues` (GUI levels tab and status bar, `karkas ai`).
- Discovery: one MCP client catalog; Goose by its own YAML (no `.mcp.json`); a global config's entry is connected
  only for the project it serves, and replacing another project's entry is reported.
- GUI: MCP form with client + optional model, "not connected" marks, `[API→MCP]` in mode mcp, the schema toolbar
  chip for the AI of the level / selected block is back. CLI: `karkas ai` lists problems and connected AIs,
  `karkas ai connect --keep-mode`.

## ADR 0057 — api_key_env holds a variable's name, never the key (2026-12-14)

- `core::is_env_var_name` / `core::looks_like_secret` / `core::key_env_problem`; `set_config_value` refuses a key as
  `api_key_env`; on load an invalid value is dropped and `ModelTier::key_env_error` set; `make_provider` fails with
  it; `check_ai_health` reports `BadKeyVariable` ("API key in karkas.toml"); no message repeats the value.
- GUI: the key variable field masks a pasted key, refuses it with a hint and a Clear button; a tier whose value was
  dropped is marked "bad key variable", its form offers the preset's variable and Save fixes the file.

## ADR 0058 — graph algorithms (2026-12-14)

- `kk/core/graph.hpp`: `Digraph`, strong components, transitive edges on the condensation (every reachability
  kept), immediate dominators (Cooper–Harvey–Kennedy), articulation points and bridges, PageRank.
- `kk/core/partition.hpp`: TurboMQ, MoJo (optimal algorithm), MoJoFM, adjusted Rand index; MoJo and the
  MoJoFM normalizer are checked against an exhaustive search over every partition of up to 6 items.
- `karkas hsgm structure`: transitive links, dominators from the entry block, cut points, rank; one line in
  the `karkas hsgm` summary. On Karkas itself: 6 of 17 drawn links are transitive (apps.gui → libs.code via
  libs.agents, ...), no articulation point, libs.core and libs.index rank first.
- GUI: toggle "fewer links" (schema toolbar, View menu) hides the transitive links of the current view.
- `kk_locate`: equally scored blocks are ordered by rank (wavkit "frames": shared.types first).
- Pending the user's approval: C-0001 adds `fn structure(Input) -> Structure` to the card of libs.hsgm.

## ADR 0059 — pins (2026-12-14)

- `kk/core/pins.hpp`: `pins.ksl` next to a block's card (or `project.ksl`), `@pin P<n>` with by, since, nested,
  until, text; limits 5 pins and 400 characters; checks E11, W10, W11 in `karkas check`.
- Agents: the stable context ends with the pins of the block an agent works on plus the nested pins above it;
  a closed ticket removes the pins kept `until` it ("note unpinned <ref>" in its result).
- MCP: pins in `kk_view`, `kk_brief`, `kk_review`, `kk_locate`; read-only `kk_pins`.
- `karkas gen guide` and every pin change write a `karkas:pins` section into `AGENTS.md` / `CLAUDE.md` in the
  block's folder; `karkas pin add|list|edit|rm`; GUI: pin marks on blocks, a "Pinned" section in the inspector
  (block and project).

## ADR 0060 — clustering of imports (2026-12-14)

- `kk/core/cluster.hpp`: deterministic Leiden (local moving, refinement, aggregation) with connected
  communities and `modularity()`; tests on cliques, rings of triangles and random graphs.
- `karkas import` cuts a folder of 12+ modules or 3000+ lines into sub-groups (includes 1, calls 2, shared
  first name word 0.5); `--no-cluster` keeps folders whole; the plan lists what it cut.
- `karkas hsgm cluster <group>`: the same cut for an existing group as an edit script for `karkas edit batch`
  (on Karkas itself `libs` splits into the agents side and the index side).

## ADR 0061 — karkas adapt (2026-12-15)

- `Engine::adapt` / `adapt_estimate`, `AdaptToolHost` (agent mode: view, read-only read_file; direct mode:
  only `submit_adaptation`), prompt `templates/prompts/adapt.txt`.
- `karkas adapt [group|all] [--direct] [--apply] [--dry-run]`: estimate first; edits of a group's own children
  kept (the rest named as dropped), scripts in `.karkas/adapt/` for `karkas edit batch` or applied at once,
  guarantees proposed as a `C-NNNN`.

## ADR 0062 — Karkas Hub client and the Karkas AI provider (2026-12-15)

- `kk/llm/hub.hpp`: device-code login, credentials (0600, never in a project; `KARKAS_TOKEN`), account,
  `HubProvider` for `provider = "karkas_ai"` (turns of schema roles to `/v1/ai/turn`, retries on 429/5xx,
  errors that say what to do), `[hub] url`; health state `HubLogin`; Karkas AI runs cost 0 in `karkas cost`.
- `karkas login|logout|account`; GUI card in Settings -> AI; `docs/hub-protocol.md`.
- Tests with an in-memory Hub: login (pending, then token, file 0600), a turn and its tool calls, retry on
  429, error texts, health.

## ADR 0063 — the graph of tickets (2026-12-15)

- Ticket lines `needs` and `parent`; `TicketStore::set_links` (existing tickets, no cycle); a ticket waiting for
  open needs is refused by `ticket run` unless `--force`.
- `core::ticket_graph`: ready, batches without shared blocks, waiting, cycles, longest chain.
- `karkas ticket add|link|ready`, MCP `kk_ready`.

## ADR 0062 update — Karkas AI not available yet; thinking blocks, keep-alive, refresh (2026-12-15)

- Without a Hub address Karkas AI is "not available yet" (GUI card with the switch off, CLI, health); the
  schema roles stay with the user's AI; a test Hub through `karkas login --hub <url>`.
- Hub turns keep opaque blocks (thinking) verbatim both ways; leading keep-alive spaces and a late error in a
  200 body are handled (retried like their status); a 401 refreshes the saved login once.

## ADR 0064 — remarks and requests (2026-12-15)

- `kk/core/remarks.hpp`: remarks (R-NNNN) and requests (Q-NNNN) as KSL records with threads; remark → pin or
  ticket; E12/W12 in `karkas check`.
- `kk/agents/requests.hpp`: accepting a request makes a ticket (behaviour) or a change (contract); accepted
  requests become done when their ticket closes and change is approved.
- `karkas remark …`, `karkas request …`; GUI marks and an inspector section; never in an agent's context.

## ADR 0065 — team mode through git (2026-12-15)

- `kk/core/team.hpp`: team.ksl (E13), boundary of a subtree (exported / foreign / context, hash), projection
  (write, frozen, read), workspace manifest; checks in a workspace limited to the member's blocks.
- `kk/code/team.hpp`: export / update a workspace (own git repository, tag karkas-base), submit a bundle,
  verify (paths, frozen files, boundary, checks in a scratch worktree, keys), accept into `integration`
  through a temporary index.
- `karkas team …`; test of the whole round trip with git on wavkit.
- Delegated tickets: the descent stops at a member's block with status `delegated` and a `delegate` trail
  line; the ticket travels with the workspace and the member's answers (ticket, remarks, requests) come back
  in the bundle. GUI: the member's initial on assigned blocks and a line in the inspector.

## ADR 0066 — team projects on Karkas Hub, the client (2026-12-15)

- `karkas hub publish|invite|join|members|assign|unassign|open|submissions|projects` and the git credential
  helper `karkas hub git-credential`; `llm::hub_api`; PUT/DELETE in the curl transport.
- Tested against the Hub (closed repository): the whole scenario with two people, git through the helper.

## ADR 0067 — tree-sitter grammars for TypeScript, Rust and Java (2026-12-15)

- Three grammars pinned by hash (`kk_ts_more`), our own tag queries, `code::analyze_tags` → `FileFacts`;
  the analyzer prefers them for .ts/.tsx/.rs/.java, the lexical analysis stays the fallback.

## ADR 0063 update — ready tickets side by side; GUI (2026-12-15)

- `karkas ticket run-ready [--parallel N]`: batches of ready tickets without shared blocks run at the same
  time in processes of their own; the tickets they unblock follow (test: two together, the dependent one
  after).
- GUI: "waits for T-…" in the ticket list, "Run ready (n)", and in the Run menu: run the ready tickets,
  adapt an imported schema (estimate first); the chat runs adapt, pin, remark, request, team and hub.
- GUI team mode: TEAM section of the project (start a team, members, add a member), assign / take back on a
  block, "What <member> gets" (boundary, written, frozen and read files); Run menu: publish to Karkas Hub,
  my Hub projects (with a Hub address only).

## ADR 0068 — pinned tools (2026-12-15)

- `tool` line in pins, `karkas pin add --tool`; workers of the block get `run_tool` for exactly those
  commands (clean environment, 2 minutes, 64 KiB); W13 for a tool that cannot run.

## ADR 0069 — nested delegation (2026-12-15)

- A member gives part of their blocks on from their workspace (team.ksl of the workspace, only their own
  blocks); verification there counts their blocks only; the work climbs back level by level; a member's
  team.ksl never reaches the organizer (test: organizer → alice → bob and back).

## ADR 0070 — karkas gen ci (2026-12-15)

- `.github/workflows/karkas.yml`: the karkas release checked by hash; pull requests get `karkas check --base`
  as a comment and in the summary, failing on new errors only; pushes to main get `karkas check`.

## ADR 0071 — the look of karkas-gui (in progress, 2026-12-15)

- Done: a quiet blue-grey palette held by tests (`theme_colors.hpp`, `palette_test.cpp`), Inter and JetBrains
  Mono in the binary, outline icons, the new logo, motion (`anim.hpp`: hover, sections, the chosen block, popups
  and dialogs; Settings → "Smooth animations"), a dot grid and neutral cards on the schema.
- Done later: the menus and the search, one title row per panel, the tree and the inspector, the chat as
  a conversation, the start page, the reference in the binary, the settings in rows, panels that never cover each
  other.
- Then: seven palettes to choose from, the first grey one among them (`theme::kPalettes`, `palette` in gui.json);
  icon tabs of the bottom panel stay icons; names never run into their numbers (`ui::name_value`).
- Then: a light variant of every palette and its switch, a moon and a sun (`light` in gui.json, `theme::kLift`).
- Then: windows are resized by any corner, docked panels where their borders meet (`corners.hpp`, `corners_test.cpp`).
- Then: import of code is a button of the New project dialog; keys are chosen in Settings → Keys and named nowhere
  else (`keys.hpp`, `keys_test.cpp`, `keys` in gui.json).
- Then: the demo video, the GIF and the pictures of the README are taken again in the new look (`docs/media`);
  `--record` records the start page too.

## Versions are called alpha (2026-12-16)

- The GitHub releases and the README say "alpha version"; tags, files and the Latest mark stay, because the
  GitHub Action, `karkas gen ci` and the download links use them.

## ADR 0072 — several selected blocks, agents by name (2026-12-15)

- `scope a.b, c` in tickets; `--block` repeatable; changes of cards outside the scope are refused; every agent sees
  the scope. One block starts at that block, several start at the orchestrator with the blocks and their links.
- GUI: Ctrl+Shift+click selects blocks of any level (schema and tree), lit with the links between them until Esc;
  the chat's scope is the selection; `/worker`, `/tester`, `/architect` with a list after "/".
- `agent worker|tester|architect` in tickets; `--agent`; MCP `agent`. The orchestrator picks the block, the named
  agent takes the request there.

## ADR 0073 — files open in Karkas (2026-12-16)

- Fixed: a code file opened in a browser and a card in a word processor (`xdg-open` by file type). Files, cards and
  places of problems open as tabs; one button of the tab starts a text editor found by `core::editor_command`
  (`editor_test.cpp`), never the desktop's choice.

## ADR 0074 — built and tested on Windows itself (2026-12-16)

- Presets `windows-native` and `package-windows-native` (MSYS2 UCRT64 GCC), LF everywhere (`.gitattributes`), ASCII
  names of test cases, a UTF-8 manifest for the test programs, `karkas-gui --scale`.
- Fixed on the way: the ticket's test files and the paths of `compile_commands.json` did not reach their programs on
  Windows. Open: T-0004 (quotes in a command for cmd.exe), T-0005 (a pin's tool outside the project).
- Verified with the Windows tools under wine only: 641 of 646 tests pass. The other five need git
  (3) or python3 (1), which wine did not have, or are about speed (1). A real Windows has not been tried yet.

## ADR 0075 — the MCP client starts by itself (2026-12-16)

- `[agents] launch` is "auto" when no file says otherwise: Claude Code, when installed, takes the waiting turns; "off"
  turns it off. A `kk_task` of an MCP client stays with that client (T-0003).
- Where nothing starts by itself, a button over the chat or the words `serve the karkas agents` start it once; the
  words go out while the waiting command runs (they could not: the chat was busy with that very command).

## ADR 0076 — the clients of the project start by themselves (2026-12-17)

- Settings → MCP: "Start the client by itself" is a switch. In "auto" `llm::launch_clients` names the headless clients
  connected to the project (Antigravity `agy -p`, Codex, Gemini CLI, Qwen Code, OpenCode), else Claude Code; each turn
  goes to its own client. The chat's yes (`serve the karkas agents`, `/serve`, the button) starts any of them.
- Sessions start outside the project with a karkas server `--only-agent --client <id>` of their own (per-client config
  in the folder, `-c` for Codex); clients other than Claude Code are told to use only the two tools. An API tier's
  model goes only to its vendor's client. A failed session is a warning with its stderr's last line.
- Tests look for clients in their own home (`EngineOptions::discover`, `Chat::set_discover`). Not tried with real
  Codex, Gemini CLI or Qwen Code; Antigravity's flags were checked against `agy --help` and its log.
- A session's PWD is its own folder (OpenCode took its project from karkas-gui's PWD and served another project's
  karkas: "Thinking..." for ever). `kk_agent_next` says at once that a run is not of this project; the run view says
  "Waits for <client> (<time>)" while no client took the turn.
- Disconnect: the menu of a connected MCP client in Settings → Connections, `karkas ai disconnect <client>`
  (`llm::disconnect_mcp_client`): the client's karkas entry, its tier and the pins that named it go. Later the same
  day: a connected AI shows Disconnect in place of "Connected", for keys and local servers too
  (`llm::disconnect_api`, `karkas ai disconnect <provider>`); the dashes of the sketch's lines and borders have a fixed
  length (`dash_runs`), they stretched with the distance between the blocks.
- write_card refuses a card's own errors (E02, E07, E08) and names the lines its kind takes: Test_game's design ended
  with an entry holding fn and inv and a shared block with est, and those 6 errors blocked every ticket. A ticket
  blocked by schema errors names them (up to 10), and the chat keeps the lines of a command's error in the error.

## ADR 0077, 0078 — the terminal, design mode, dialogs (2026-12-17)

- The bottom panel has a tab Terminal (ADR 0077): the user's shell in the project's folder through a PTY of our own
  (`apps/gui/pty.cpp`: posix_openpt; ConPTY on Windows, compiled with MinGW, not run on Windows), its screen kept by
  libvterm 0.3.3 (new dependency: the system's, else the pinned tarball). Colors (16, 256, 24-bit), full-screen programs,
  mouse reports, bracketed paste, scrollback of 5000 lines, selection, copy and paste; box drawing and block elements
  are drawn into the cells. While it has the keyboard only Ctrl+Shift chords and Ctrl+` stay commands. One I/O thread
  per terminal; the GUI thread feeds at most 256 KiB a frame. Tried in the window: zsh, bash, vim (edit and save),
  top, Ctrl+C, Ctrl+L. Not done: several terminals, CJK glyphs (the font has none).
- Design mode (ADR 0078): "+", Add block, a dragged link, Delete and Undo work on the sketch while the mode is on; the
  real schema's edits wait until it is left. Blocks of the sketch have functions and ports (the dialog, "Add function or
  port...", rows with points on the canvas, links to them); `check_sketch` counts them and the architect keeps or
  explains each. "Add block..." of the canvas menu in the mode crashed (ImGui assertion), fixed; a new sketch block goes
  where it covers no other block.
- Dialogs are sized to the window (`fit_dialog`, `ui::dialog_size`): the preview of a change (42 x 30 em) did not fit a
  1024 x 600 window at scale 1.5 and held the whole window with its buttons outside it. They can be resized, come back
  onto the window, and the preview of a form has Back, which opens the form filled as it was (an empty purpose no longer
  loses what was typed). Enter in any field of the new block's form opens the preview.

## Beta 0.3.0-beta.1 (pre-release, 2026-12-17)

- Version 0.3.0 with the pre-release label `-beta.1`; nightly merged into main first (the same tree the packages
  were built from).
- Packages for Linux and Windows rebuilt (libvterm from the pinned tarball, static: `KARKAS_SYSTEM_DEPS=OFF`) and
  checked as before: Linux needs libcurl, libsqlite3 and glibc 2.38+ (the GUI also libGLX and libOpenGL), C++ runtime
  static; `karkas check` and `hsgm` of the packaged CLI on a wavkit copy; Windows `--version` and `hsgm` under wine.
- Pre-release v0.3.0-beta.1 on GitHub ("early alpha"); v0.2.1 stays the latest release.

## ADR 0079 — a project in `lang auto` settles on the language of its code (2026-12-18)

- Found on a platformer made with `lang auto`: the project stayed in `auto`, so every build of the agents was "build
  ok" with nothing compiled, no test ran, and Run asked CMake to build a folder without CMakeLists.txt. Ten blocks
  were marked implemented without their C++ ever being compiled.
- Now the first build after the first code settles it (`code::settle_auto_lang`, before every build of
  `TestService`): the languages of the blocks' code become `lang` with what `karkas init` gives that language (C++:
  build, std, test doctest and the rules); Rust, Go, Python and JavaScript get their usual commands where none is
  set. Run then builds the generated program (`build/<project>`) and runs it.
- Run of a project without C++ and without a build command builds nothing (it was a CMake error). The one program
  of a project's own build becomes its `run_command` (`agents::adopt_sole_program`).
- Checked: the green triangle on a new `lang auto` project with C++ code builds `build/hello` and runs it; on a copy of
  the platformer the build now shows the compiler's errors. Tests 694, all pass. Noted: T-0006 (check is silent about
  a C++ leaf with code and no api/).

## ADR 0080 — tiles as windows on a tiling Wayland compositor (2026-12-18)

- Found on Hyprland: menus, combo lists and tooltips opened in a panel sent out as a window became windows (tiles)
  of their own, and a panel sent out could not be brought back from its own window.
- A small patch of ImGui at configure time (cmake/PatchImguiViewports.cmake, switch `kk_imgui_stay_in_their_window`,
  set on Wayland) keeps popups and tooltips inside the window that opened them.
- A panel that is a window has a first row with its name and "Back into the main window"; a right click on the row
  lists the places; the window manager's close docks it back. Windows of the desktop get spots far right in ImGui's
  space, apart from each other, also when restored at the start.
- Checked headless (virtual positions on X11): popups stay in their window, the button and the close dock back.
  Script commands for it: `win N`, `wclose N`, `wsize N W H`, `press`/`release`, `windows`.

## ADR 0081 — another AI may run a ticket that stopped on a human (2026-12-18)

- Found on the platformer: after switching the agents from opencode to Antigravity, Continue on its tickets was
  refused with "nothing changed since". The AI of the agents is now part of what "changed" means.
- The ticket card and the chat say when a ticket was worked on by another AI and offer "Continue with the new AI";
  a refusal in the chat offers "Run anyway" (`--force`).

## ADR 0082 — the project window (2026-12-18)

- Asked for in bugs-karkas.md (4): a "Project" at the top with the AI and everything about the project.
- The menu Project opens the project's pages of the settings window: About the project (card, folder, languages,
  rules, blocks, how the agents work), Build, run and tests (the commands of karkas.toml with what an empty one does,
  "Fill in the usual commands" for Python, JavaScript, Rust and Go), AI connections, Who works where, MCP; it also
  opens project.ksl and karkas.toml. Settings keep appearance, schema, keys and the reference.
- `core::set_config_value` puts a new key under its commented line or after the section's last setting, not after the
  comments that follow the section. `code::usual_commands` is public. Texts say "Project -> AI".
- Checked headless on wavkit and a new Python project: the pages, the menu, a command typed and saved, cleared and
  removed, the usual commands filled in. Tests 703, all pass.

## ADR 0083 — why the platformer could not get built (2026-12-18)

- From the logs of Test_game (T-0004..T-0006): a worker's fix was judged by the whole project's build, which failed on
  blocks the ticket had not reached; Antigravity's quota (429) was waited for 30 minutes and reported as "did not
  answer"; the orchestrator read for all its 8 steps and ended with no decision.
- The check of named blocks builds their targets only (`code::cmake_targets_of`, `runner::BuildOptions::targets`); a
  session that ends on its client's quota fails its run's turns at once with the client's own text and what to do
  (`RunLauncher::quota_reached`, `McpQueue::fail`); an agent's last step is said in its tool results; a C++ worker is
  told that a header is included by its file name (the platformer's code guessed paths).
- Checked on a copy of Test_game: `karkas test physics` builds physics alone and passes 8/8 (before: "build failed" on
  level, entities, player, audio); level, entities, render and shared.types now show their own errors.

## Beta 0.3.1-beta.1 (pre-release, 2026-12-18)

- Version 0.3.1 with the pre-release label `-beta.1`: ADR 0079 to 0083 since 0.3.0-beta.1 (a `lang auto` project
  settles on its language, popups and windows on tiling Wayland, another AI may run a stopped ticket, the project
  window, a block checked by its own build, a client's quota said at once). nightly merged into main first.
- Packages for Linux and Windows rebuilt and checked as for 0.3.0-beta.1.

## ADR 0084 — the first run on a real Windows (2026-12-18)

- A site project on Windows 11 waited for Antigravity and OpenCode without end: `karkas-gui.exe` had written
  `"command": "karkas"` into their configurations with no karkas on PATH, and a session that ended with exit 0 and no
  answer was waited for as long as `mcp_wait_s`.
- One lookup of the CLI (`core::karkas_cli`) and of the clients (`core::find_installed`); an entry whose command cannot
  start is not "connected" (`[DEAD ]` in `karkas ai`); a run repairs its own entries (`llm::repair_mcp_entries`); a turn
  that two sessions left unanswered fails with the client's words; a lost network is tried again for two minutes.
- From the whole suite on that machine (GCC 16.2, UCRT, preset windows-native): `Watcher::stop` never returned; commands
  like `build/app` did not run in cmd.exe; a program with probes never ended (karkas_probe.hpp: run `karkas gen probe` in
  existing projects); with ccache the generated tests matched no file and passed; paths in errors were absolute.
- The launcher's tests run on Windows too; the reference project writes its test files to the system's temp folder and
  the benchmark looks for `wavkit.exe`. Tests 701 on Windows, 700 pass. Left: an unchanged index update takes 120 to
  140 ms there (budget 100 ms), in a release build too.

## ADR 0085 — a ticket finishes by itself (2026-12-18)

- The platformer again: four tickets for one broken build, two quotas, a ticket closed as done over a build that failed.
  Workers repaired a build that breaks between blocks one block at a time, and answered for what was broken before them.
- The project is built and tested before the first agent (`ITestService::check_project`, ninja goes on after errors);
  only what was whole then and fails now is a regression. Plans are sorted by the links. A header its card describes is
  written by the program when the build needs it (`write_missing_api`).
- A request for the build goes to one repair agent for all blocks, without the orchestrator (`Sandbox::project_wide`,
  prompt `repair.txt`, `[roles] repair`, `[limits] max_steps_repair`); so does a block that uses a broken one, and
  what is left before closing.
- Finished work closes only after the whole project builds, nothing that was whole fails, and the changed blocks make the
  calls of their cards (new drift rule D10). Otherwise the ticket is escalated and names what is left.
- A quota that resets within six hours is waited for and the run goes on by itself; a pause is of one client
  (`.karkas/mcp/paused/`), another AI is not held.
- Measured on the platformer as it was before T-0005 (the table is in the ADR): one start, 164 s and
  $0.63 to a game that builds, passes its tests and opens its window; 0.3.1-beta.1 had three blocks of it repaired after
  three starts; one agent without Karkas needed two prompts and $0.78 for the same.
- Found by measuring: a turn over 50,000 characters reaches Claude Code's model as a 2 KB preview (`McpTurns` now cuts the
  middle), and a test that prints megabytes took the parser of the results minutes.

## ADR 0086 — blocks without api/, pages that load what exists, errors that end no run (2026-12-18)

- The first web site made by Karkas's agents (29 min, 77 sessions, $3.69) opened without its style and its pictures, and the
  human had to say so twice. The ADR lists the seven causes.
- `report` has `left`: what other blocks still need keeps the ticket open and is sent to them; an approved card change
  frees its blocks for one more send.
- Outside C/C++ (`core::flat_blocks`) a block keeps its files in its folder: cards, `approve L0` (skeletons), `implement all`; no api/
  to write or freeze, prompts `worker_files` and `composer_files`, the stylesheet last. Briefs, removal, merge, `karkas run` follow.
- New drift rule D11 (a page loads a missing file, or a module as a classic script); `core/page.hpp` reads the tags of a page.
- Errors of the cards: the architect may not report over them, `karkas design "<text>"` changes a design that exists and keeps
  the idea, a ticket has them corrected first while L0 is not approved or with Auto.
- Mode mcp: roles without a model entry run on the connected client, a lost network of a Claude session is tried again, its
  limit is waited for by the clock it names.

## ADR 0087 — where the work stands, for a new chat (2026-12-18)

- The main chat is what costs: on 2026-12-18 it read 78.5M tokens from the cache in 347 calls (about 233K a call), a whole site
  run of Karkas's agents 1.8M. A chat can be cleared only when the next one knows where the work stands.
- `Index::now()` (`karkas now`, MCP tool `kk_now`): goal, rules, state, changes that wait, tickets, decisions, what was tried, what was
  done, the next step, the places to look at, the blocks; at most 3000 bytes, made without a model. pigs_site 1.5 KB, Test_game 2.1 KB.
- `.karkas/now.ksl` (`core::note_now`, `core::load_now`) keeps what only the working model knows: `decided`, `tried`, `next`, `done`, one line
  at a time. `done` clears `tried` and `next`.
- `karkas ai connect claude` and `init --ai mcp:claude` put a SessionStart hook (startup, clear, compact) into `.claude/settings.json`; the
  user's settings stay, `disconnect` takes it out. `kk_now(done=...)` and the end of a closed ticket say that the chat may be cleared.
- Measured with `karkas chat` (ADR 0088).

## ADR 0088 — a chat that stays small (2026-12-19)

- `karkas chat` (libs/metrics/chat): steps, size and price of the chats of Claude Code on a project, from its transcripts. `kk_now(done=...)` ends
  with the line of the chat.
- `karkas ai connect claude` writes three hooks: the digest (ADR 0087), the size of the chat at the end of an answer (`[limits] chat_tokens`), and
  big code files in pieces (`[limits] read_bytes`); `--chat-model` sets the model of the project's chats.
- `core::pieces_of`, `Index::code_of`, tool `kk_code`, `karkas code`, `read_file(name=...)` for the agents: one function instead of a file.
- `kk_drift`, `kk_changes` and `kk_run_tests` are short when nobody asked for one block.
- An `ask` about a block of at most 12 KB is answered by the program with its code; the orchestrator gets `decided` and `tried`.
- `agents::fix_simple`, `karkas fix`: paths of pages and forgotten includes of the standard library, before the repair agent.
- The chat of karkas-gui has `/now`. D09 no longer takes `clock::now()` for a call into a block (T-0007).

## ADR 0089 — a window nobody looks at (2026-12-19)

- On Wayland karkas-gui stood still, with all its tiles, while its main window was on a hidden workspace: the swap waited for a sign that never
  came. The program now keeps the time between frames itself there (`apps/gui/pace.hpp`).
- The idle window no longer draws 60 frames a second on Wayland.
- A tile next to the main window fills its window, without a black band at its right and top (T-0008).

## Release v0.3.2 (2026-12-19)

- Version 0.3.2 without a pre-release label: ADR 0084 to 0089 since 0.3.1-beta.1. nightly merged into main; the one release on GitHub, marked as
  the latest. The seven earlier releases were removed at the user's wish, their tags stay; a workflow of an older `karkas gen ci` needs
  `karkas gen ci --force`.
- Checked: 857 of 857 tests on Linux, `karkas check` 0 errors; under wine 823 of 839 (the 16 that fail need git, cmake or a compiler there, or the
  100 ms budget of the index).
- Packages for Linux (glibc 2.38+, libcurl, SQLite 3) and Windows built from this tree. The packaged window of Linux in a nested Hyprland: hidden, side
  by side and with only a tile visible; the packaged window and CLI of Windows under wine. Not run on a real Windows.

## ADR 0090 — what a client spent, and a page that runs (2026-12-19)

- From the first game made on Antigravity (pig_wash, its KARKAS_BUGS.md): `$0.0000` for 2.4M tokens, a page that "Permission denied" stopped, a session
  that served another project, a budget that ended a finished run, four runs lost to empty answers.
- Antigravity's sessions report their tokens (`--output-format json`), priced by `[prices]` or the list price of its model; a run without a price is
  said to have none (`karkas cost`, the Costs tab). The estimate of a turn is fitted anew on 81 sessions.
- `karkas run` opens the page of a web project in the browser, runs the entry script of an interpreted language and picks the program named like the project.
- `KARKAS_SERVE_PROJECT` in the environment of a session: its karkas serves the project of the run.

## ADR 0091 — names that meet, runs left half done, what every client spent (2026-12-19)

- Data one block makes and a third one gets is found from the cards: the worker that gets it sees the maker's notes and files, the maker is written first;
  W14 (no note names its keys) and D12 (a key is read that nobody gives), both told to the agents while they can still correct it.
- A block whose run ended before its report is marked and taken again by `implement`.
- Gemini CLI, Qwen Code, Codex and OpenCode report their tokens themselves. `karkas test` names the test files by block.

## ADR 0092 — a small project is one session's work (2026-12-19)

- From the user's measurements of pig_wash: 13 minutes block by block against 4 in one session, a feature 10.8 against 1.5.
- Outside C/C++ up to 12 blocks and 200 KB of code (`[limits] one_session_blocks`) one agent, the builder, writes the whole project (`implement all`) and does its
  tickets without orchestrator and tester; a plan of a few blocks in a larger project goes to one too. What it leaves goes the way it went before.
- Who puts a new program together is asked once for a test that runs the real blocks together (`no_whole_test`).
- A unit test may load the block whose data its own gets (no D02).
- Outside C/C++ a failing test is told to the block it belongs to: a block is answered for its own tests, the whole project for all (`failed_tests_by_block`).
- Measured on one game of 7 blocks, one run each: written in 319 s against 389, $0.90 against $1.28; a feature across six blocks 132 s against 777, $0.35 against $2.16
  (the per-block feature was measured before the correction above).
- Cards: C-0006 and C-0007 (three functions of the ADR 0091/0092 work, the builder's invariant, `failed_tests_by_block`).

## Version 0.3.3 (2026-12-19)

- ADR 0090 to 0092 since 0.3.2, without a pre-release label. Not published: the READMEs and the action's example name 0.3.2, the release on GitHub.
- Checked: 892 of 892 tests on Linux, `karkas check` 0 errors. The Linux package was installed on the user's laptop; no Windows build was made.

## ADR 0093 — the designer, and agents switched off (2026-12-22)

- Asked by the user: an agent that looks at the graphic result after the work, and a switch in the chat for the tester and the designer.
- The designer (`templates/prompts/designer.txt`, tier medium) takes screenshots at 1280x800 and 390x844 of the page of a web project (a headless
  Chromium, Chrome, Edge, Brave or Firefox, `[design] browser`) or of any program (`[design] screenshot_command`), reads the code and reports
  defects by block; it writes no file. It looks at the end of a ticket whose work is done and after `implement`; its defects go to the builder or
  the workers, the project is checked, it looks again, at most two fixes. Screenshots in `.karkas/design/<ticket>/`.
- A tool result carries pictures: image blocks for the Claude API, data URLs for OpenAI-compatible APIs, files named in MCP turns and sent as
  image content by `kk_agent_next`/`kk_agent_act`. A model that sees none says so; Karkas Hub's tier is skipped.
- `[agents] tester = false` writes no new test (the existing ones still decide; `/tester` by name still runs); `[agents] designer = false` no look.
  The chat: menu → Agents with both switches, a chip by the input names what is off.
- Cards: C-0008 (`take_screenshot`, the designer's and the tester switch's invariants, pictures only from .karkas/design/). In the tree of blocks
  (ADR 0094): C-0012 (`build.screenshot`) and C-0013 (`agents.engine.designer`, its tools in `agents.tools`).
- Checked: an MCP run on a page with an unreadable title: the designer found it, the builder corrected the stylesheet, the second look was in order.

## ADR 0094 — the tree of blocks is the build (2026-12-22)

- `src/<layer>/<leaf>` in eight layers (base, project, analysis, edit, build, models, agents, apps): 81 blocks instead of 14, and the cards are the links of the
  libraries (`cmake/KarkasBlocks.cmake`). The engine is steps over a desk; the window is 17 leaves (C-0011); approved changes C-0009, C-0010, C-0011.
- Long functions that did several things in a row are objects of steps: the canvas, the layout, the lexical reader, an agent's run, the window's loop, the terminal, the
  list of changes, the MCP server's door. Each checked by outputs before and after, the tests and 63 pictures of the window.
- `karkas check` on its own tree: 0 errors, 182 warnings become 21 (D09 knows local names and `::f`; D04 finds a type under the name of the card; `tests/support` is no
  orphan). The `_WIN32` parts compile again after the move (MinGW syntax check).
- Checked: 903 of 903 tests on Linux, `karkas check` 0 errors and 21 warnings (ADR 0094: what is left). No Windows build was made.
- Then the designer of `nightly` (ADR 0093) came into the tree: 83 blocks, 924 of 924 tests, 0 errors and 22 warnings (the new one: the step
  `agents.engine.designer` has its tests in `tests/integration`, as the other steps of the engine).

## ADR 0095 — formulas of parts, and the search by them (2026-12-23)

- From the plan of the user ("search of blocks by guarantees") and the user's own addition: a block is divided into small narrow parts, each with a formula of its own, and the
  general block puts its formula together from theirs. A change is compared with the formula of its part; nothing above it is read again while that formula stays the same.
- The language: `part`, `give`, `need`, `proof`, `area` on the cards, `words.ksl` with the words, 17 predicates that come with Karkas; checks G01 to G34. A new layer
  `guarantees` between `analysis` and `edit`: comparing claims, the division, the assembled formulas, the search, slices, what is behind its code, what a commit costs to read again.
- Models are asked in five places, each on a tier of its own: `marker` and `critic` (`karkas spec mark`), `translator` and `localizer` (`karkas spec find`), `linker`
  (`karkas spec link`); the tester writes tests from guarantees without seeing the code (`karkas spec prove`). `--dry-run` says the price first, `[spec] budget_usd` stops the rest.
- What stands behind a guarantee is measured: each test alone in a copy of the project with the lines it runs (`spec tests`), small wrong changes (`spec mutants`), the smallest part of a
  change that breaks a test (`spec shrink`). `karkas spec review` and `karkas check --base` tell first what a change guarantees differently.
- The agents: a ticket starts with the search once half of the parts have a formula; a worker that changed code under a guarantee says whether it still holds.
- The window: "Parts and formulas" in the inspector, a tick confirms a guarantee, the price before the writing.
- `karkas trial`: the measurement on real tasks, announced and closed by sums before it runs, five sides, a hidden test for each task, thresholds of the gates (bench/README.md).
- Measured without a model: tokens to read again after a commit, median: this repository 157,584, 42,799 and 24,401; zstd 30,356, 6,780 and 4,767 (whole blocks, parts, functions). The graph finds 95.1 % of the calls the
  compiler sees in zstd and 96.1 % of those in this repository; a search among 1,000 parts for ten needs takes about 40 ms.
- Repaired on the way: the build Karkas made up for imported code with a Makefile (it compiled nothing and left files behind), the names of functions after an export macro and
  what stands behind a comment inside a macro (C headers), numbers written as text in calls of the MCP server.
- Karkas on itself: the new layer has its formulas, the shop and ADR 0097 included (68 parts, 208 guarantees, words.ksl), written by hand from the code; the older layers have none yet: that costs money.
- Checked again before the next stage, on projects in Python, JavaScript and C++ and on this repository. Repaired then: tests that were not asked again when only a constant had
  changed, functions that counted as run because their file was loaded, a change of a Python file within the same second that was never run, a word of another language taken for a method (`done`,
  `include`), calls of `.at()` and `.every()` taken for calls into a block, programs left running after a timeout, proofs that name a test that is gone.
- Found when the whole branch was read again: a tracked folder is moved out of the project and a link takes its place, then the copy the tests run in could remove the files behind the link. What lies behind a
  link is now neither copied nor changed nor removed. And a call with a namespace in front (`agents::mark` inside `Engine::mark`) was taken for the method it stands in, so the formula of the group above the
  marker missed its main guarantee.
- When tests vouch for a guarantee was decided wrong at first (half of the wrong changes have to be noticed by its own tests: a function that keeps two promises failed for the other one). Since C-0045: half
  of them, or some while all tests of the block notice four of five.
- Not done without the user: a trial with models (gates G1 and G2 of the plan). The next stage was begun on the checks above and the user's word, not on these gates.
- Approved changes C-0014 to C-0038 and C-0045; the blocks of the old bench and the trial are in the group `agents.bench`.
- Checked at that point: 1247 of 1247 tests on Linux, `karkas check` 120 blocks, 0 errors, 26 warnings. No Windows build was made.
- Open at that point, repaired on 2026-12-24 (ADR 0099): T-0009 (`karkas edit --dry-run batch` writes the edits), T-0010 (every program started is slow where the limit of open files is high), T-0012 (export macros in
  the api of an imported C or C++ library), T-0013 (`agents.engine.designer` calls a function of `project.records` without a link on its card, and no check says so).

## ADR 0096 — the shop of ready blocks (2026-12-23)

- 27 nodes and 4 kits in `templates/shop`: cache, retry, rate_limiter, circuit_breaker, idempotency, event_bus, job_queue, scheduler, outbox, permissions, sessions, passwords, login, validator, logger, feature_flags, router,
  messages, settings, migrations, search_index, pager, undo, save_file, fixed_step, object_pool, state_machine; `web_service`, `desktop_editor`, `game`, `worker`. Each a card with its formula, code in C++, Python and JavaScript
  (passwords have none in C++: that would take a library) and its tests. All of it is new and only uses what the language brings.
- A layer `shop` between `build` and `models`: the catalogue, the choice by guarantees (the smallest sets of nodes that give what is asked, what two nodes have in common), taking a node as a change C-NNNN, the check by
  small wrong changes, a block of a project as a node of one's own folder.
- Where one meets it: `karkas shop`, the tool `kk_shop`, the page "Ready blocks" of the window, the architect of a new project, who names a node on a card and leaves the rest to the program. Imported projects get none
  from an agent: replacing code that works is a decision of a person (`--anyway`).
- Every node was measured in every language it has: the share of the small wrong changes that its tests notice stands on its card and counts for these files only. A test of `shop.catalogue` holds every node to the rule of C-0045.
- The tests of all nodes run in ctest too (`tests/nodes`); a test takes nodes into a Python, a JavaScript and a C++ project, approves them and runs their tests.
- Approved changes C-0039 to C-0044.

## ADR 0097 — a model of one's own for the formulas (2026-12-23)

- `karkas spec lessons` writes the formulas that tests or a human vouch for as questions and answers, `[models.x] answers = "schema"` holds a model to the form of the answer, `karkas spec mark --afresh` and
  `karkas spec accept` measure whether it may take the place of a stronger one. How to go through it: docs/own-model.md.
- Checked without a model: every lesson is the question a marker gets, word for word, and a model that knows the lessons writes the same cards again; the acceptance on made-up answers (ADR 0097).
- Not done: no model was trained and none was asked. That costs a machine or money.
- Approved change C-0046.
- The tests without the window ran with address and undefined behaviour sanitizers (preset `asan`) for the first time since the tree was rebuilt. They found two texts read after they were gone, both older than this work: the
  names a TypeScript file exports by a list, and the blocks behind many call lines of a card (a view said "127 calls of 72 blocks" where there are 47, T-0014). Repaired; no finding is left, the C++ nodes of the shop included.
  The code that works side by side (models asked at the same time, tests run at the same time, the queue and the sessions of a client) ran with the thread sanitizer too: no race.
- Checked, ADR 0095 to 0097 together: 1621 of 1621 tests on Linux (54 of them the nodes of the shop), `karkas check` 128 blocks, 0 errors, 24 warnings (19 steps and panels whose tests are in `tests/integration`,
  5 files without a block). All nodes of the shop in one project: 27 in Python, 27 in JavaScript, 26 in C++, no error, their tests pass. The parts for Windows were compiled, not run.
- Not planned here: the subscription and the background agent of the plan are decisions about a product, as the plan says itself.

## ADR 0098 — the chat is an assistant that has Karkas (2026-12-23)

- A plain message of the chat goes to the AI of the settings and no longer straight to the agents: it answers, looks something up first, or gives the agents the work and tells what came of it. "привет" costs one request and starts
  nothing in the project; before, it made a ticket and a build.
- `karkas talk "<message>"` is the same assistant in a terminal, with the same conversation (`.karkas/chat.jsonl`). New block `agents.engine.talk`, prompt `templates/prompts/assistant.txt`, `[roles] assistant`,
  `[limits] max_steps_assistant`. API, local server and MCP client (started by itself) serve it through the same loop.
- It can do what the chat can: tickets, design, expand, implement, approve, the other commands, the views of the MCP server, reading files. An approval needs the human's own words from the conversation, or the button; the
  program checks the quote. After the button it goes on with what the change was for.
- The window: no switch between task, bug and idea; answers as Markdown that can be selected and with links into the project; tickets, waiting changes and next steps as cards and buttons under the answer; messages written meanwhile
  wait their turn. `/task`, `/debug` and the other commands are as before. The notes assistant talks in plain words too.
- Checked with scripted models, with the program against an HTTP server of the test, by pictures of the window with a stand-in AI, by hand as the MCP client, and in the window in mode mcp with a stand-in client that Karkas
  starts (a greeting; a task through a worker and the orchestrator back to the answer). Not checked: a real AI, a real client, Windows.
- A message costs the program itself half a second in a project of 129 blocks, the rest is the time of the AI.
- 1687 of 1687 tests on Linux, `karkas check` 129 blocks, 0 errors, 24 warnings (the same as before).
- Not there: answers word by word, talking while a ticket started from the chat runs. T-0015 (`karkas change reject` also rejects a change that is written already) is repaired since (ADR 0099).
- Approved changes C-0047 to C-0052.

## ADR 0099 — repairs after the formulas, the shop and the chat (2026-12-24)

- Twenty errors that were written down on the way are repaired: T-0009, T-0010, T-0012, T-0013, T-0015 and fifteen places of the reports. One more was found meanwhile: the window read all code again whenever some program
  wrote into a hidden folder of the project.
- Readers and checks: functions and classes behind macros like `LIB_API` are what they are (6000 headers of a Linux system: places the parser cannot read 86,928 before, 16,869 now), a function may be named `operator_count`,
  D09 sees calls into shared blocks no card names, a folder that may not be read hides nothing behind it.
- Speed: a program starts in 5 ms where it took 352 (limit of 500,000 open files), `karkas check` after one edit of this repository 12 s and not 38, `karkas spec review HEAD~1` 35 s and not 83 (debug builds).
- Tools: `edit --dry-run batch` writes nothing and shows every edit, an approved change cannot be rejected, the plain tests of Python run without pytest, wrong changes are tried in the values of template strings, `trial known` pays
  for no answer twice.
- Four small ones that had only been written down are repaired too: tables of document pages keep their words whole; a sketch is marked as given when its turn comes, not when it is put into the queue (`karkas task --sketch`);
  two windows that write what waits in the same moment lose nothing; the project window no longer says that Karkas writes the CMake of imported code with a Makefile.
- The chat: every block goes to the AI once, an old "yes" counts for nothing new, tables can be selected and keep their words whole, messages that wait outlive the window, a sketch waits its turn while the chat works.
- The errors that are as old as the branch `nightly` were repaired there too, by commits of the same day.
- The tickets that were older than all this followed on the same day. T-0001: blocks of a level lay on each other at an interface text of 150 % and on a display of another scale; the schema has a text of one size at
  zoom 1 now, and a larger text of the window shows it larger. T-0004: on Windows a command with quotes did not reach cmd.exe as it was written; `base::run` starts programs through `win::Child` there, not through reproc.
  T-0005: `\x`, `C:x` and `\\server\x` counted as paths inside the project. T-0006: `karkas check` was silent about a block with C or C++ code and no header; one D04 names its functions. T-0002 was repaired on 2026-12-16
  already (6597c56) and is closed now.
- The program did not build for Windows since the blocks were divided: `base.templates` used a library it did not name, and the shop had a public field `near`, a word windows.h makes nothing of (`closest` now).
- Approved changes C-0053 to C-0059.
- Checked: 1739 of 1739 tests on Linux, `karkas check` 129 blocks, 0 errors, 24 warnings (the same as before); the program cross-built for Windows builds and tests the reference project under wine, and the tests of
  `base.os`, `project.records`, `models.client` and `models.connect` pass there (106 of 106). Not checked: the other tests and the window there, Windows itself, a real MCP client.

## One branch (2026-12-24)

- `architecture` came into `nightly`: the tree of blocks, the formulas of parts, the shop, a model of one's own, the chat as an assistant and the repairs (ADR 0094 to 0099) are in the one branch the work goes on in.
  Until then `nightly` had kept the old layout (`libs/`, `apps/`), and each repair of 2026-12-24 was written twice.
- The 23 commits `nightly` got since ADR 0093 repair in the old layout what is repaired in `src/` too. Compared before the merge: of its 953 tests 928 have the same name here and 25 another one or another block, each looked
  up; no command, option, tool of the MCP server or setting is missing, and no line of the program without its counterpart. So the merged tree is that of `architecture`. Three things came
  over by a commit after the merge: numbers in a test the compiler warned of, the test of a call with `::` in front (D09), and two rules `nightly` had on its cards (C-0060).
- Numbers of changes: in the messages of those 23 commits C-0009 is the change of the repairs. Here C-0009 is the tree of blocks, and the repairs are C-0053 to C-0059.
- The programs of a build are `build/dev/src/apps/cli/karkas` and `build/dev/src/apps/gui/karkas-gui` now. An old build folder can go on being used, but its old programs stay beside them (`build/dev/apps/...`).
- A Karkas from before this branch (0.3.3 and older) does not read cards with formulas (`part`, `give`): in this repository it loses 38 of the 129 blocks and reports 191 errors. Whoever works here needs the new program,
  also where an AI client starts it as its MCP server.
- Checked on the merged tree: 1740 of 1740 tests on Linux, `karkas check` 129 blocks, 0 errors, 24 warnings (the same as before). The build for Windows was made of the same code before the merge.

## Version 0.4.0 (2026-12-24)

- The number the user gave the merged branch: ADR 0094 to 0099 since 0.3.3 (the tree of blocks, the formulas of parts, the shop, a model of one's own, the chat as an assistant, the repairs), without a pre-release label.
  Cards with formulas need this version; 0.3.3 and older do not read them.
- Not published: the READMEs and the action's example name 0.3.2, the release on GitHub.
- Checked: 1740 of 1740 tests on Linux, `karkas check` 0 errors. The Linux package needs the same libraries as that of 0.3.3 (glibc 2.38) and was built without a warning. Its programs were tried on the reference project
  (check, build and tests), a new project with a node of the shop, this project, as an MCP server, and the assistant against a stand-in AI; the window by pictures. 14 older projects read as with 0.3.3: `karkas check` of
  both versions says the same, word for word. It was installed on the user's laptop. No Windows package was made.
- Found by a picture: T-0016, a line of the inspector is cut in a narrow panel. Open.

## After 0.4.0: the window ended while a panel was widened (2026-12-24)

- Widening the chat or the shop makes the panels under the schema narrow, the terminal among them. When the line of its
  cursor (a prompt, a typed command) was wrapped and needed more rows than the terminal had, libvterm 0.3.3 called
  `abort()` and the window was gone. `kk::gui::Terminal` breaks such a line anew on a taller screen and cuts that to its
  height; the text goes to the scrollback. Two more errors of libvterm at a new size are kept away too (ADR 0077).
- Seen, not repaired, all of it in libvterm: a line of the scrollback longer than the narrow terminal comes back cut when
  the terminal is widened; a terminal made lower than the first row of a scroll region ends the window (ADR 0077);
  `CSI n b` with no character before it never ends; a window title that comes in pieces can, seldom, read past the memory
  (in which order was not found out). The last two have nothing to do with the size.
- The five tests `nodes/save_file` share one folder in /tmp: with `ctest -j` one of them fails now and then, one after the
  other they pass.
- Open tickets: T-0017 (what libvterm still does not survive), T-0018 (a run of tests cut by the time limit is taken for failing tests), T-0019 (the worker is shown `impl/` where the folder is
  `src/`), T-0020 (the folder of the `save_file` tests).
- Checked: the window with the terminal and a long line in it, the chat and the shop pulled wide and narrow (8 ways; 0.4.0
  ends in 5 of them); some 36,000 random runs of a terminal with memory that may not be touched around libvterm's;
  1742 of 1743 tests with `-j4` on Linux, the one of `save_file` alone. Not checked: Windows, the release build.

## After 0.4.0: six places where Karkas made a repair weaker (2026-12-24, 2026-12-25)

- The error of the section above was repaired twice by the same model, with Karkas 0.4.0 and without it. The repair made with Karkas was the weaker one, and six places of
  Karkas had a part in it. The user asked for all six to be repaired: ADR 0100, changes C-0061 to C-0066.
- Builds and tests run to their end. What is ended is what has written nothing for ten minutes (`[limits] silence_s`), what the user stops, and what writes more than 256 MB. The old two limits have no effect.
- A run that was ended says "not finished", and no ticket closes on it.
- A step of an agent runs the tests of its block, all tests run before the work and once before the ticket closes. A command of one's own for one block: `[test] block_command`.
- Before the ticket of a bug closes, another agent than the author tries to break the repair and writes tests; what it breaks goes back to the block in the same ticket. It costs a session more for each
  bug; `[agents] tester = false` leaves it out, and the ticket says so.
- What is left of a bug stays in its ticket: the same symptom, or the same cause by another way, is the same bug.
- The client of the mode `mcp` may read, build and test for itself. The instructions of the MCP server are shorter than 2,048 characters now, for older versions of Claude Code cut the rest away.
- Agents, messages and guides say the folders of a block as the project calls them (`src/`, not `impl/`). In a project with names of its own five rules did not work because of the usual ones: what a member of a
  team may not change, D08, the files a page may mean, the files a brief names, the review of a subagent's work.
- Found on the way and repaired with it: "Stop" of the window left the tests running; `karkas test` ended with 0 when the project's own tests had failed.
- A whole bug ticket was run on a copy of Karkas' own source through the MCP server, its turns answered by hand. That showed two faults no test had: without a model in karkas.toml the one who tries the repair was of the
  cheapest tier, and the turn it got had lost the code of the repair. Both are repaired.
- Tickets: T-0018 and T-0019 closed. Open: T-0016, T-0017, T-0020, T-0021 (in the mode `mcp` without models in karkas.toml no run that failed goes to a stronger tier; seen in the same run, older than this work).
- Checked: 1850 of 1850 tests on Linux, `karkas check` with 0 errors. Built for Windows and run under wine: the tests of `base.os` and `build.testing`, 55 of 55.
- Not checked: a ticket with a real model, a computer with Windows. The installed 0.4.0 has none of this yet.

## After 0.4.0: the window and the library (2026-12-25)

- The hint of the chat is wrapped and stays inside its field, however narrow the panel is.
- The chosen one of the tabs over the schema has a line under it, like the tabs of the other panels.
- Another level of blocks is shown at once: 24 ms from the double click instead of 7.0 s (Karkas' own source, debug build). ADR 0101, change C-0067.
- The inspector has four tabs: Files, Block, Conditions, Code. "Parts and formulas" is called "Formal promises" and is a page of the guarantees. ADR 0102, ticket T-0016 closed.
- The shop is the library now, a tab in the place of the schema (ADR 0103, changes C-0068 to C-0074):
  - 14 more variants of ready blocks, on SQLite and on Argon2id, in Python and JavaScript. The same tests hold for every variant, each is measured.
  - A block is described roughly or line by line. The program says for each line who has it (`shop.wanted`), without a model; `karkas shop find --function … --gives …`, `kk_shop(functions, gives)`.
    What only the code on a base gives is named with it, and the page of the block opens there: "a cache that survives a restart", «кэш на диске» are `cache` on SQLite (C-0074).
  - When somebody asks for it a model reads what the blocks do and names those that fit (`librarian`, `karkas shop ask`).
  - The page of a block has the choice of its language and of what its code stands on. What works together comes in one language.
  - Another variant comes in the place of the one the project has, while nobody has changed its code (`karkas shop take cache --base sqlite`, "Replace with this variant"). A block that was removed and taken again no longer
    keeps the code of its first variant in silence. A block asked for in C++ that has no code in C++ says `lang=cpp` and waits for the agents; before, its Python code was laid under that card.
  - Beside C++ a ready block of another language is whole: nobody is sent to write its `api/`, `approve api`, `implement` and D08 do not wait for one.
- Tickets: T-0016 closed. Open: T-0017 (what libvterm still does not survive), T-0020 (the folder of the `save_file` tests), T-0021 (in the mode `mcp` without models no run that failed goes to a stronger tier), T-0022
  (beside C++ the tests of a block in another language are never run; found while the library was tried in such a project).
- Checked: 1969 of 1969 tests on Linux, `karkas check` with 0 errors. What changed compiles for Windows too. The window was looked at in some thirty pictures: dark and light, Russian and English, 1600 and 1000 pixels wide, text at 150 %, an empty project, one with
  imported code, one in C++. The librarian was tried with a stand-in for a model that answers over HTTP.
- Not checked: the librarian with a real model, a computer with Windows. The installed 0.4.0 has none of this yet.

## Release v0.4.1 (2026-12-25)

- The user's word: version 0.4.1, `nightly` merged into `main`, the one release on GitHub, marked as the latest. It has all of ADR 0090 to 0103 since 0.3.2; 0.3.3 and 0.4.0 were never published. The release v0.3.2 was
  removed, its tag stays; a workflow of an older `karkas gen ci` needs `karkas gen ci --force`.
- Both READMEs are written anew for this version. The GIF and the video are gone from them and from the release at the user's wish; the pictures in `docs/media` are of the present window. The example of the GitHub Action names v0.4.1.
- `karkas` of a package carried the path of the folder it was built in (0.3.2 and 0.4.0 too): `karkas bench` looks for the reference project there. The packages carry none now, bench takes `bench/wavkit` and `tests/fixtures/wavkit` of the
  folder it runs in, and packing stops when a program names that folder (`cmake/MakePackages.cmake`).
- Checked: 1969 of 1969 tests on Linux, `karkas check` 131 blocks, 0 errors, 23 warnings. The Linux packages need what those of 0.3.2 needed (glibc 2.38, libcurl, SQLite 3; the window OpenGL too); unpacked, installed into an empty folder and
  removed again; the packaged programs tried on the reference project, the window by a picture.
- The build for Windows with its tests stopped wherever Karkas brings its libraries itself (`KARKAS_SYSTEM_DEPS=OFF`, the presets `windows` and `windows-native`): `kk_test_agents` used fmt without linking it. The programs were not touched by it.
- All 99 test programs of that build under wine: 1765 of 1802 cases. Of the other 37, 26 need git and 9 Python or a Unix shell, which that wine does not have; one is a limit of time; one is T-0024.
- That run found a fault of the program: `karkas spec tests` on Windows said that no test runs a line of C or C++. gcov compares the folder of the sources letter by letter, and Karkas gave it with `\`, CMake with `/`; the reason of a failed
  test kept the path of the copy for the same cause. Repaired in `build.evidence.rig`, the packages are built after it. T-0024 is what is left: the counters lie under the path of the project twice, above 260 characters none is found.
- The Windows packages need the same libraries of Windows as those of 0.3.2; unpacked and tried under wine: the command line on the reference project, the window with its schema and the library by pictures. Not checked: a real Windows, and a
  real model for "Find with AI" and for the new order of a repair.
- Seen while the pictures were taken: T-0023, a block a change proposes inside a group is not shown where the levels are opened in place. Open, with T-0017, T-0020, T-0021, T-0022 and T-0024.

## The library of all, stage 1: what a block says of itself (2026-12-25)

- The user's word: the library goes online, with blocks of other people that are checked first, on Cloudflare. Seven stages; this is the first one, it needs no server (ADR 0104, C-0076 to C-0078; C-0075 was rejected for a link that was missing).
- `node.ksl` knows the author, modes, rights, limits, the versions of what a node takes and the libraries it is linked with. `about.md` and an example for each language belong to a node.
- `shop.rules`, a new leaf: what a node lacks before a library of all may take it. `karkas shop check <node>`, `karkas shop about <node> [--lang cpp]`, `kk_shop(about=...)`. The page of a block in the window shows its author, modes, limits and rights.
- What a block in C++ needs from outside is linked by the build (`cmake/library.cmake`), `karkas shop verify` runs the example too.
- `camera_2d` in C++, Python and JavaScript is the first block by these rules: nothing is lacking, its tests notice 99 to 100 % of the small wrong changes. Taken into an empty project in C++ and in Python, its tests pass there and the example runs.
- The 27 blocks of before lack an author, a description, limits and examples; 12 of them ask to change their code in C++. That is the next stage.
- Nothing of it is on a server, and nothing is released.

## The library of all, stages 2 and 4: every ready block by the rules, and the library in the internet (2026-12-25)

- The user's word: everything on the free address of Cloudflare. Stage 4 came first, stage 2 fills it (ADR 0105 and 0106, C-0079 to C-0083).
- **`karkas shop update`** (also `karkas library update`, and the button of the Library tab) brings the blocks from https://karkas-library.abdurahmanilahunov.workers.dev into `~/.local/share/karkas/library`. Every project reads them from there, without
  a network. `[shop] library` names another address, `""` switches it off. The program never goes there by itself.
- The catalogue is signed (Ed25519), a block is checked by size and SHA-256, an older catalogue is refused, a withdrawn version is offered to nobody. New leaves: `base.seal` (sums and signatures, Monocypher 4.0.2) and `shop.online`.
- `karkas shop publish <blocks> --site <folder> --key <file>`, `--withdraw id@N --why "…"`, `karkas shop key <file>`: how the library is made. The folder with the site and the key are not in this repository.
- **All 28 blocks and 4 kits lack nothing**: author, description in English and Russian, limits, examples. Twelve C++ blocks are templates now and take any type (their version is 2); before, one had to put a type into their code.
- Found on the way: a kit could not fulfil the rules (they asked for a description, the check of a node forbade it every file); the example of `job_queue` used C++23, a project of Karkas builds C++20.
- Not there yet: a newer version is told of, but taking it into a project that has the older one is work by hand; two authors cannot have a block of the same name; nobody but the owner of the key publishes.
- Found by the suite: a C++ block that is a header alone counts as unwritten, a paid worker would be sent to it. The twelve have a source file, `check_node` asks for one; for blocks outside the library it was open (T-0025, repaired below).
- Checked: 2039 of 2039 tests, `karkas check` 0 errors and 23 warnings as before; the tests of the ten C++ blocks measured anew notice 97 to 100 % of the small wrong changes. Against the live address: all 37 files are the ones that were made,
  `shop update` brings 32 blocks into an empty folder and says "nothing new" the second time, the button of the window does the same; without a network it fails and the blocks stay. `cache` and `router` taken into a new C++ project build and pass (17 tests).

## The library of all: a moderator before it, sign-in, and T-0025 (2026-12-25)

- The user's word: repair the fault that was found, every block passes the user as the moderator, people register with GitHub or Google, the account says who is a moderator.
- **T-0025 is repaired** (C-0084): a C++ block that is a header alone, with a body for everything it declares, counts as written. It gets no skeleton, and `karkas implement` builds and tests what is there first; a worker is sent only to a block
  whose tests fail. In doubt (a declaration without a body, a function of the card that is in no header) it counts as unwritten as before.
- **A moderator before the library** (ADR 0107, C-0085 to C-0088): `karkas shop bundle <block>` makes the file an author hands in on the page, `karkas shop release --key <file>` signs what was approved on the moderator's computer, after a question
  for each block. The idea of offering unchecked blocks with a mark is given up.
- The server has a program and a database now (the same free address): sign-in by GitHub and Google, sending a block, the queue with the code and its differences, approve, return or refuse with a remark, the rules. It is not in this repository.
- Not there yet: the sign-in is switched off until its owner has made an app at GitHub and at Google; the tests of a block of somebody else run in no isolation, a moderator only reads the code (the next stage); Karkas 0.4.1 has none of these commands.
- Checked: 2055 of 2055 tests, `karkas check` 0 errors and 23 warnings as before, 27 tests of the server. On this computer the whole way: handed in, approved, signed after a yes, brought by the program. At the live address: the catalogue and all
  blocks are byte for byte those of before, `shop update` works, a request from another page, without a sign-in or with a wrong signature is refused; an author's way was walked with a trial account, which was removed again. Not checked: a real
  sign-in with GitHub or Google, and a real release at the live address.

## The library in the side bar, blocks dragged onto the schema (2026-12-26)

- The user's word, while looking at the window (ADR 0108, C-0089, C-0091 and C-0094): the list of the library stands in the place of the explorer and the page of a block has the whole middle; the update is a small icon in the upper right corner and says one word.
- **A block is dragged from the list onto the schema**: on a group it comes into that group, on a block that block calls it, on the empty place it stands where it was let go. "Approve" and "Reject" stand beside it. The two fields "into which
  group" and "who calls it" are gone from the page. It works on an empty project too.
- The page draws a block as a block, functions and guarantees in one picture. Its languages are a list that opens, with those the project has. The filters Topic, Language and Base have a field that looks them up.
- T-0023 is repaired in part, as the drag needs it: with all levels open a new block inside a group is drawn. When the change was not dragged there, it still stands right of the other blocks, outside the frame of its group.
- Not there yet: a block of the library opened as a project to look at (the user's idea, together with several projects as tabs); the pictures of the library in both READMEs show 0.4.1 and are to be taken anew with the next version.
- Checked: 2070 of 2070 tests, `karkas check` 0 errors and 23 warnings as before. Looked at in pictures of the Russian window: the list at the width of the side bar, the page of a block, a drag over the empty place, a block, an open and a closed
  group, a drop on each of them and into an empty project, the approval beside the new block, the search inside a filter. Not checked: the light theme, the English window, Windows, a drag over a locked schema.

## The rest of the notes: models by place, projects as tabs, an account, one's own blocks, a zip (2026-12-26)

- The user's word: everything that was open in the two lists of notes, and what they asked for while looking at the window.
- **How much a model thinks, and which model** (ADR 0109, C-0095): both are chosen for the task at hand, a block, a level or a role; `claude:sonnet` names a model of an AI without an entry of its own. A client that does not know a level is started without it.
- **Projects as tabs** (ADR 0111, C-0097): under the menu, open again at the next start; a group opened as a project; a ready block opened to look at. Three bugs of the first form, found by the user, are repaired: the start page that stayed after a project was opened, the cross of a tab
  that is not in front, the strip above the menu. The first menu is called Karkas.
- **An account of the library** (ADR 0110, C-0096): sign in from the window or by `karkas shop login`, a page of the settings to leave or to delete the account. **Saved** blocks stand on a shelf of their own.
- **Newer versions and one copy** (ADR 0112, C-0098): `karkas shop renew`, `shop tidy`, W15 for a block that stands twice.
- **Blocks of one's own, handed in from the window** (ADR 0113, C-0099, C-0100): "Add to my blocks", what it lacks, "Hand it in to the moderator". Code of others is tried apart: `karkas shop try`, bubblewrap without network and home; `.github/workflows/library-check.yml` does it on GitHub.
- **Common types** (ADR 0114, C-0100): eight types with a meaning, `karkas shop types`, `karkas shop join`, and two new blocks that turn one into another: `coordinates`, `colors`.
- **The library opens after the sign-in, and no block is built into the program any more** (ADR 0110 point 4, ADR 0116, C-0103): the first look brings them from the internet. The words and the types stay in the program.
- **A zip of the project or of a block** (ADR 0115, C-0101): "Export to zip" and "Send to the Karkas library" in the menu Project, `karkas export`.
- The README is short; what it had stands in `docs/features.md` and `docs/building.md`. The action is ready for the Marketplace, publishing it is for the user.
- Checked: 2143 of 2143 tests, `karkas check` 0 errors, 24 warnings (one new: `shop` has 10 children). In pictures of the Russian window: the tabs, a tab in the back closed, the start page, the pages of models, the export of a group, the account, the closed library, and
  the first look that brought all 32 blocks from the live address. A bundle whose test looked for the home folder, the network and keys found none of them; the one file it saw is the program of Karkas itself. A sign-in from the window has been made at the
  live address. An exported project unpacks to the same files. Not checked: a paid session with a chosen model or effort, the proof of stage 3 (an AI that builds from ready blocks alone), handing a block in from the window at the live address, the workflow on
  GitHub, the light theme and Windows.
- Found and left: T-0026, Karkas aborts when a program ends while its line in /proc is read.

## A block is a zip, moderators, the owner signs in the window (2026-12-26)

- The user's word: authors hand in a zip only, moderators download it, unpack it and say yes, the shop shows the card of a block with its description; the owner signs at the end. ADR 0117, C-0104 and C-0105.
- `base.zip` reads archives (its own inflate, limits held while unpacking), `shop.online` publishes, signs and brings blocks as zip, the catalogue has format 2 with functions, guarantees and the date. `karkas shop bundle` makes `<block>-<version>.zip`,
  `shop release` has `--look`, `--yes <sha256>` and `--json`, `shop publish` has `--after`.
- The window: Settings, Account, "Signature of the library", for whoever has its key.
- The site (its folder is not in this repository) is new: a shop of cards drawn as blocks on the canvas of Karkas, a page for each block, a page to hand a zip in, the way of each block, the page of a moderator with the download first, moderators named by
  the owner.
- Checked: the full suite (2157 tests). On this computer with a trial key and the real program: a block handed in, downloaded by a moderator (the same bytes), tried, approved, signed in the window, brought by `karkas shop update`; the site's 55 tests; the two readers of an archive against each
  other on about 96,000 damaged ones. Not checked: the new site on Cloudflare, `library-check.yml` with a zip, Windows.

## An AI searches the library of the internet; version 0.5.0 (2026-12-26)

- The user's word: put the new site and the zip library online, make its search as good as the one in the window, and release 0.5.0 once an AI finds blocks in the library of the internet for whoever is signed in, not only on this computer.
- **The site is live** with the 34 blocks as zip, signed anew (catalogue 7, format 2). Its search stands in a bar that stays: words in any form, slips, the wrong keyboard layout, Topic, Language, Base and Access as lists with a search of their own.
- **An AI searches what is in the internet now** (ADR 0118, C-0106 to C-0108): `kk_shop` of the MCP server and of the chat, the architect, "Find with AI" and the commands `shop find`, `list`, `show`, `take`, `renew` bring what is new first, at most every ten minutes, and say in the last line what they
  looked through. Without a sign-in or the internet they search the blocks on this computer and say that.
- Two bugs found on the way. The chat (`karkas talk` and the window) had no `kk_shop` and no tools for guarantees at all, as it read an index without a schema. A library folder that a person had filled would have been written over by an update; it is refused now.
- **T-0026 is repaired**: a program that ended while its line in /proc was read ended Karkas too, the window as well. It came up a second time in the suite.
- The pictures of the READMEs show the present window; both READMEs, `docs/features` and the manual name the online library and who searches it.
- Checked on the live site: all 69 files are the ones that were made; the program brings the 34 blocks into an empty folder; a trial account handed in a block with the program and an archive of 500 KB through the page's own way, read them back byte for byte, took one back, and was removed
  with all it had sent. `kk_shop`, `karkas shop find`, `karkas design` and `karkas talk` found `login`, `passwords` and `sessions` with an empty folder on this computer, the agents with a stand-in for the model. Not checked: a paid model, a moderator's decision at the live address, the light theme.
- 2168 of 2168 tests on Linux, `karkas check` 0 errors and 25 warnings. The Windows build with its tests, under wine: 1733 of 1788 cases; the other 55 need git, cmake, python3 or sh, which are not there, one is a speed limit and one reads the end of a line. It found a missing link to fmt in `models.catalog`.
- **0.5.0 is released** (PR #9, tag on the merge commit, four packages, Latest). The packaged programs bring the 34 blocks from the live library on Linux and under wine. `lto1` needs room for its files: with `/tmp` in memory the link of the Linux package ended with "Disk quota exceeded", `TMPDIR` on the disk helped.

## A list of models shows each once (2026-12-26)

- The user's word, with a picture of the list of AIs (the same four models of Claude under `strong`, `medium` and `cheap`) and of the field beside it: arrange it better, and what is that second one? ADR 0119, C-0109.
- One connection is one group and each model stands in it once, as "Opus 5.5", with what the project has it for at its right end. "Who works where", the toolbar of the schema and the chat's menu show the same list. The columns have names, Model and Thinks, and the
  list of the second begins with a sentence that says what it is. `karkas.toml` is written as before.
- Checked: 2172 of 2172 tests, `karkas check` 0 errors and 25 warnings as before. In pictures of the Russian window: the page with one connection and with three, a choice made and written, the chat's two menus. Not checked: the light theme, the English window, Windows, a paid session.

## A run of 135 minutes that came to nothing: five defects (2026-12-26, bugs.txt 31–35)

- The user's word: why did Karkas take so long for the task, and why did it not finish it. The log of the run on an imported C++ game in mode mcp said it: new blocks reported as done that no target of its CMakeLists.txt compiled, workers that failed for the errors of other blocks and went up to the strong model,
  30 s of waiting at the end of each ticket for the session that waited for the ticket, tickets held in a block the assistant had guessed, and 1157 lines of the game replaced by stubs without a word.
- Repaired: what the build leaves out is compiled by itself and named; the errors of a build belong to the blocks whose files they are in; the wait is gone; the assistant's block is where the work begins; code that would be nowhere any more is said once before it goes, and kept.
- Not covered: projects with a `[project] build_command` of their own, of which Karkas does not know what it compiles (covered since, ADR 0121).
- Checked: 2185 of 2185 tests on Linux, `karkas check` 0 errors and 25 warnings as before. On copies of that game in three states: a new block outside of the build is named and compiled by itself, the errors of `game.scenes.playing` are found and not charged to `game.scenes.house`. Not checked: a run with a paid model, Windows.

## Karkas writes its blocks into the build, and seven remarks of a user (2026-12-26, bugs.txt 36–44)

- The user's word: what was left open must be repaired too (a person writes new blocks into CMakeLists.txt; of a build command nobody knows what it compiles), and the seven remarks of `cat-karkas-verdict.md`, the report on a game in a page whose pictures Python draws.
- **CMakeLists.txt** (ADR 0121): a block beside imported code goes to the target that compiles its users, with its headers and the blocks it uses, at the end of its ticket and at `karkas test <block>`. **A build command** is asked what it compiles: CMake, Meson, ninja, make, a compiler, a plain script.
- **The language of a block** (ADR 0120): `lang` on a card or a group, else files and links tell; W16 where nobody does. A page with Python behind it stays a page: its starter files are classic scripts.
- Readers of data without a link count as dependents, the tests of a group run, D09 looks at what a call is made on, the answer to a proposal is short, six notes on a card.
- Found on the way: the short form of a build log left out the linker's line about a function that is there twice, and a project without a test command lost the note on what its build leaves out. Both repaired.
- Checked: 2202 of 2202 tests on Linux, `karkas check` 0 errors and 25 warnings as before. 20 unusual `CMakeLists.txt`: 18 programs build with the new block, two stay for people (a target made by a function, by a loop). 20 build commands: 16 are read, of the other four Karkas says that it does not know (a script with variables, Python, a shell substitution, a makefile that wipes its output). `pkg-config` in a compiler call is read, by a test. On a copy of the imported game `game.scenes.house` gets into the program and its own linker errors show. On the project of the report the false D09 are gone and `rules.shift` names its readers. Not checked: that project through the MCP server, a run with a paid model, Windows.

## Karkas as a tool of the user's own AI (2026-12-31, ADR 0122 and 0123)

- The user's word: `for-birthday` took hours, asked all the time and came out broken. Why not make Karkas a tool: it gives the schema and its logic, an ordinary chat does the work, and no "Karkas AI" is needed. Then: do all that is planned.
- **Mode "tool"** (`[agents] mode`), the way of every new project: Claude Code, Codex, Cursor or another client works in its own chat with 31 tools of Karkas, the agents of Karkas are off. Projects made before keep them. A change of the schema that passes its check is applied at once; it waits for a person when the switch is off or imported code would lose a function others call.
- **`karkas done` / `kk_done`**: the program says whether the work is done. Cards against code, build, tests, the started program and its window under Xvfb, all compared with the snapshot before the task. New for it: D13 (declared, written nowhere), test files that check nothing or that no build takes, calls that imported code lost.
- **`karkas undo`**: the project is kept before each message, 20 times, outside of the project and without git.
- **The hooks of Claude Code** take the snapshot and send a chat back that changed the program and was not checked, twice at most. A question or an answer is never held up.
- **The first change says the language**, a taken block says whom it is handed (`takes=`), an entry block is reminded of what its card does not say. `login` of the library is version 2.
- **The window**: the panel "Task" in the place of the chat, marks on the schema, "Go back" with the files that are lost by it. The group "Karkas AI" is gone from the settings.
- Tried on a copy of that game with its sources put together again, by a client without a model: the emptied first screen is an empty window, the emptied fishing scene a stub by name, the hook holds twice and then tells the user, `karkas undo` brings every file back byte for byte. The whole check takes 9 to 13 seconds there.
- Not done, since it spends the subscription of the user: a small game and a small delivery service by Claude Code in this mode, with and without Karkas. The agents stay in the program until that is measured.

## Code nobody has cut is a box (2026-12-31, ADR 0124)

- The user's word: the notes of a friend on the import. A map of a whole old project is made for nothing and is full of errors that are none.
- **`karkas import` in mode tool makes one card**: `files ./`, `box open`; the libraries of others are closed boxes that nobody reads or cuts. Projects with the agents of Karkas are cut as before (`--whole`, `--box` choose).
- **`kk_cut` / `karkas cut`** takes files, folders or functions out into a block and names what crosses the border: calls both ways, variables, the environment, files, functions handed over. A variable written on both sides takes its owner along, or the cut is refused.
- **The test of a border** runs on the code of the snapshot and on the present one. Passed there and failed here is `behaviour`; it holds the work until it is repaired or a person accepts it (`karkas accept`, the button in the panel Task).
- **The way in it**: views show the folders of a box, `kk_locate` names its files and functions, `kk_code` gives one of them. In the window a grey tile, inside a map of the folders.
- Tried by hand on copies, in a debug build: calc, a game, a game engine and zstd give 1 to 4 cards and 0 errors, 0.1 to 0.4 s. On zstd `xxhash` cut out: its 11 callers and 9 tests are those grep finds; a border test in C; a change of the text alone is DONE in 23 s with its build, a changed shift is named `behaviour` with both hashes, `karkas undo` brings the file back.
- A fresh reviewer tried to break it, twelve faults were repaired: a border test counts only when it fails without the files of the piece, so one that reaches the new code from the old folder through a link, or tests nothing, is said; what fails on both codes is told and not kept; an acceptance holds for the behaviour that was seen and no later one; `kk_cut` reads the names imports give (`import * as P`, `from pkg import mod`) and says what it cannot tell; git decides what of a folder belongs to a box (C-0133).
- Not done, since it spends the subscription of the user: one task in zstd by an AI, with the map of before and with the box.

## What a ready block needs is said (2026-12-31, ADR 0125)

- The user's word: the notes of a friend on the library. A block that silently needs something, or changes under those who use it, costs more than it saves.
- **The passport**: a card names each library from outside with one version and its licence. An import nobody named refuses the block; so does a licence nobody knows. Code whose library asks something of the program or of changes in it (GPL, AGPL, LGPL, MPL) is not offered; asked for by its name it comes with a word about that.
- **An answer says what is inside** (`note`), where a function gives back more than a plain value.
- **A new version is tried beside the blocks that take it**, by their tests and their examples; one that breaks a neighbour does not go out. The tests of `login` worked with stand-ins and noticed nothing, so the example of such a block works with the real ones. In a project the tests of the blocks beside a new version run after the approval.
- **`karkas shop unused`** and the view of a taken block name the functions nobody calls. Nothing is cut out.
- **A new block, `data_table`**: a table on a page, sorted, in pages, with one chosen row, by mouse, keyboard and screen reader; plain JavaScript or React. [How a block is made](library.md) is written down.
- Found on the way: helpers of JavaScript tests were laid into a page as modules their tests could not load, and counted as functions of the block. Both repaired.
- A fresh reviewer tried to break it, eleven faults were repaired: "the tests pass" was said where none had run; a React table was laid into a page of plain scripts; a library of the C++ build needed no licence; `(MIT OR Apache-2.0) AND GPL-3.0`, `MIT, GPL-3.0` and `BSL 1.1` counted as free; an import in a text of JavaScript counted; a C++ block with the name of its library hid it; the code on SQLite was not tried beside its neighbours.
- Fifteen blocks have a version more for their notes and licences, among them `login` 3 and `passwords` 2. Published on 2027-01-01 with `data_table` and `save_file` 2: catalogue 8, 35 blocks. The pages of the site with the new rules are live since the same day.

## Four tickets repaired (2027-01-01, T-0027 to T-0030, C-0136, C-0137)

- **T-0027**: each case of the tests of `save_file` in C++ has a folder of its own, so they may run at the same time; its example too. Six programs at a time: the old tests failed 186 of 900 times, the new ones 0 of 5400. The block is version 2.
- **T-0028**: the check of what a block does beside computing counts comments and empty lines: it names the right line, and an import under a comment is seen. It sees an import however it is written: over several lines, several in one line, `from os import system`, and what stands as a value in a text. The look for keys and the one for unused functions left out empty lines too.
- **T-0029**: a script laid into a page keeps the indentation of its code, and nothing is put into a text of several lines. Code laid flat by 0.5.0 still counts as the library's, and a newer version can come in its place.
- **T-0030**: the window waits for its threads before the program ends (`Aside` in `apps.gui.work.model`): the look for AIs, the facts of the start page, the look into a folder, the question for the models of a client. The windows are hidden first; what still reads after two seconds is ended with the program.
- A fresh agent tried to break the repairs. The first one of T-0029 broke a script with a quote in a regular expression (`/"/g`): the reader of JavaScript knows them now. Compared with a real parser (acorn) on 3992 files of npm packages: it differs in one minified file and in the first line `#!`.
- Noted, not repaired: T-0031 (no formula for such a block, in 0.5.0 too) and T-0032 (a false alarm for a raw string in C++).

## Roles for the subagents of a chat (2027-01-01, ADR 0126, C-0138 to C-0141)

- The user's idea: the roles of Karkas's agents as wrappers an AI takes for its subagents, or builds its own on.
- **`kk_brief(role, block, task)`** gives the whole order; `kk_brief` alone lists the roles, `karkas brief` is the same in a terminal. Six come with Karkas: architect, worker, tester, checker, finder, designer (`templates/roles`, new leaf `project.roles`).
- **Roles of a project**: `.karkas/roles/<name>.md`, on top of another role or alone. A file that is no role is named with the reason and hides no other.
- **Claude Code** has them as subagents `karkas-<role>` in mode tool, without a model; those that only read have no tools that write files.
- Karkas starts nobody. Modes api and mcp are as before.
- Not measured: whether a chat does better with the roles needs paid runs.

## Small faults behind the four tickets (2027-01-01)

- The second reader of the repairs of T-0027 to T-0030 found nothing that breaks them, and a few smaller faults. Repaired, each with a test that failed before:
- The reader of JavaScript: a letter that is not ASCII is a name (`<p>Вход / Выход</p>`), in TypeScript `a[0]! / 2` divides, a text with many `${` that nothing closes takes no time (160 of them took more than half a minute).
- A text over the ends of lines of Windows gets no spaces when a script is laid into a page. `module.require('fs')`, `globalThis.require('fs')` and `require?.('fs')` are seen.
- The window waits three seconds for its threads, not two: a client that has to be made to end needs two.
- Noted, not repaired: T-0033 (`kk_review` shows a diff without its indentation).

## Roles, after a second reader (2027-01-01, C-0143)

- A file for Claude Code that a person changed or copied stays: its mark ends with a hash. Before, a question for the list of roles wrote it anew or took it away.
- A broken file with the name of a role of Karkas takes that role away instead of giving the plain one without a word. Files that are no UTF-8 or too long are named.
- **MCP**: a file that is no UTF-8 no longer turns the answer of a tool into an internal error (`kk_code` had that fault too).
- The order for an architect no longer forbids the cards; a role that does not say what to give back is asked for a report; a block without tests says where they go.

## The blocks that had no newer version (2027-01-01, ADR 0127, C-0142)

- The user: these blocks do not fit the rules of the library. The check found nothing in them, so they were read by hand; three of the 18 were right (camera_2d, colors, coordinates).
- **Faults in the code**: the name of a field forged a second line of `logger`, and its C++ let U+0085, U+2028 and U+2029 through; `messages` in JavaScript ended in an error for a key like `constructor`; `rate_limiter` with a burst below 1 let nobody pass for ever; `fixed_step` with a step of 0 seconds had no answer. `permissions` could include a role and not take it out again: `exclude(role, other)`.
- **Found by a second reader**, each repaired with a test that failed before: `outbox` in Python counted a message as sent when `deliver` was async and never ran; a secret word with a big letter in it hid nothing in `logger`; an error inside of `good` came out of `load` of `save_file` instead of the copy; `fixed_step` stood still for ever after one frame time that is no number; `rate_limiter` in JavaScript answered NaN for a rate without an end; `messages` in C++ said "1.5 file".
- **Cards**: twelve blocks and `save_file` say what comes back when nothing does, and what is handed over. Their Russian settings have no English words.
- The tests of the published versions pass with the new code too: nobody who takes the newer one loses something.
- **Kits**: each has a program where its blocks work together, eleven in all. `check` asks for it, `verify` runs it, a new version of a block is tried by it.
- The check sees two of these faults by itself now: an answer that may be missing, a kit without an example.
- New versions of 15 of the 18 and of `save_file` are published (2027-01-01, catalogue 9). Taken from the library into empty projects with 0.5.0 and with this program: no errors.
- Noted: eight blocks published before have English words in their Russian tables (cache, idempotency, job_queue, retry, search_index, sessions, settings, validator): with their next version.

## One mode, and what the window lacked in it (2027-01-01, ADR 0128 to 0131, C-0144 to C-0146)

- The user: the agents on chosen AIs off, then both modes of agents; each block with an AI of its own; a button that starts the AI; lists for the language and the build instead of CMake alone; a dialog that opened too small.
- **The agents of Karkas are switched off** (`own_agents_on`): every project works with the AI of the user, whatever mode its file names. The code stays, its tests have a door of their own. What they can do moved to [agents.md](agents.md).
- **Language and build from lists** on the page "Build, run and tests": the usual builds of each language with their commands (`kk/edit/builds.hpp`), found by the files of the project. CMake is one of them: with another one no CMakeLists.txt is written and the check uses the commands.
- **A click on an AI opens its chat** in the folder of the project, in a terminal or in its window. The grey notes of the panel "Task" are short or gone.
- **A block has an AI of its own** (`[blocks]`, the button over the schema, the menu of a block, "Who works where"): the person opens it with the block as its task, or the AI they talk to hands it the work, `karkas hand`.
- **Dialogs are as high as what stands in them**, up to the edge of the window. "Send to the Karkas library" had a list that scrolled in a dialog that scrolled.
- Tried for real with a program of its own each: Meson, Make, Cargo, Go, Node.js, npm, unittest (`builds_test.cpp`). The other builds are not installed here.
- A second reader found twelve faults in this, all repaired with a test each (C-0147): new R and Julia projects with settings nobody could read, any Makefile
  taken for the build, C++ beside Python no longer built, own commands lost by a click, `karkas hand` that moved the beginning of the work, ran twice at once
  or went on after its terminal was closed.
- The same reader tried to break these repairs and found eight more, repaired in the same way (C-0148): an own command lost when only one of two was edited, `karkas test`
  that changed commands somebody wrote, a fault hidden from `karkas done` by the hook of the AI that got a block, new projects of Java, Lua and others that failed
  before they had code, an unknown first rule of a Makefile that was run. T-0034 went with them: a setting is written without touching any other line.
- Its last round found four: a Makefile whose `all` uploads something, a language changed after one command was edited, packages that are not installed, and, older than all
  this, `karkas ai connect codex` and `disconnect` that took other lists and comments out of `.codex/config.toml`. Repaired; after that nobody but their author looked at them.
- Not done: a real run of `karkas hand`, since it spends the subscription of the user; the clients that are not installed here (Codex, Gemini, Qwen, Cursor, Windsurf) were tried with stand-ins only.

## Four repairs from a look at the whole (2027-01-01)

- **A copy did not build where the system has no fmt**: the facts block had it in `TEST_LIBS` only. Tried with the headers of the system hidden; `own_schema_test.cpp` now holds every
  block to the libraries its own code includes.
- **With GCC 14 the places of the blocks were lost** and the assistant of `karkas talk` had no tools: two loops ran over a part of a temporary, which lives as long as the loop only from GCC 15
  on. The preset `asan` compiles with `-fno-range-for-ext-temps`, so a newer GCC shows such a loop too.
- **`karkas approve` wrote `virtual ... = 0;` behind any line with `= 0;`**: a field, a constant, a counter. Now the statement is read (`declared_fn_test.cpp`); where the place is unclear
  nothing is written and the worker of the block adds it.
- **`kk_cut` left out C functions whose brace opens in both branches of an `#if`**: they were missing from the facts, with the symbols behind them. Such a file is now read definition by
  definition, each with one branch of its `#if`s at a time and in the namespaces that go with them (`branches_test.cpp`). SQLite's amalgamation gives 400 functions more.
- A second reader tried to break them in three rounds and found 27 things, most of them broken by the repairs themselves; repaired with a test each.
- **What was left of it, repaired on 2027-01-02.** A function whose braces close in no reading (a macro holds one) costs the others nothing: it ends where its indents say. `#if`s that open and close
  namespaces over each other, or that ask for several names, go together as the preprocessor puts them together. An `#if` that cuts a statement in two (a condition, a list, parameters, a head, what
  a constructor begins with) is read with each of its branches too, and two heads go with every branch of the body. `branches_random_test.cpp` writes random programs and compares what is read with
  what all their settings give.
- **A byte that is no UTF-8 ends the program no longer** (T-0035): in a file, in the name of a file or of a folder. It is replaced where text from outside is written as JSON; the record of the
  library keeps such a name by its bytes. Only a client of MCP is not started in a project whose folder has such a name, and that is said: its settings could not name the folder.
- **Macros the parser takes for code**, found while asking why `boost/container/string.hpp` gave fewer definitions than before: `LIB_TRY { } LIB_CATCH(...) { }` is read as `try` and `catch`, and
  `LIB_END_THREADS` without a `;` no longer ends the function around it (`macros_test.cpp`). `basic_string` has 242 functions and types of its own now, 121 in 0.5.0. A `#define` without a value took
  the next definition for its value where blanks or a comment stood behind the name; so it was in 0.5.0 too.
- **What the repairs themselves had broken**, found by the second reader in three more rounds and by comparing with 0.5.0: definitions written twice, with their class and without it; a type with
  the class that ended before it; a class whose bases are named with calls of macros. Repaired with a test each. What was repaired after the last round nobody but its author looked at; it changes
  nothing in 7700 files, but for the 17 definitions more that the bases bring.
- Against 0.5.0, in 1712 files with such `#if`s, in C and others: 1931 functions and types more, 69 of the old ones not found (25 of them in `boost/container/experimental/nest.hpp`, where the
  parser had been lucky). Reading takes up to a tenth longer.
- 3000 `#elif` of one `#if` took about 20 s, now a second.

## Every ticket that was open (2027-01-02, T-0017 to T-0045, C-0149 to C-0152, ADR 0132)

- **C and C++** (T-0036, T-0039 to T-0042): what gives a member, a base or a variable its first value is called. The name of a file says whether it is C, so words of C++ may be names there. Heads of
  old C (`int f(a) int a; {`), names in brackets (`(lua_call) (...)`) and two macro blocks in a row are read. `lua.h` with `lauxlib.h`: 145 of 145 functions, before none. In 6871 files nothing was
  lost and 53 definitions were won. 12000 prototypes take 0.7 s, before 17.5 s.
- **Regular expressions and raw strings** (T-0031, T-0032): where they end is known in one place, `project.model`, and all readers ask there. A quote in `/"/g` opens no string.
- **Git's remarks are no names** (T-0045): what a program writes to its errors is kept apart where its answer is read (`RunOptions::errors_apart`). **A folder nobody may read** (T-0043) is left out, or the
  program says which one it is; it ended the program before. T-0044: `team.ksl` is written only with a name it can hold. T-0033: `karkas review` shows the diff as git gives it.
- **The terminal** (T-0017) no longer trusts its library with sequences cut in two, characters repeated too often and a size that changes under margins: of 150 random inputs 44 broke it, of 9007 none
  does now.
- **T-0021**: in the mode mcp a tier without a model of its own is one. **T-0023**: a block a change proposes stands inside its group where the group is opened in place.
- **T-0024**: the counters of a test are written under the way from the copy on, not under the whole way twice; on Windows that was longer than a path may be. A program built for Windows showed under wine that
  a drive letter counts as a folder there.
- **Beside C++ a block in another language is one of its own** (T-0022, ADR 0132): `lang python` on its card, its files in its folder, its tests with the others, and what cannot be tested is named.
- T-0020 was repaired before (08fdc46): 40 programs of these tests at once, none failed.
- **The index** kept what it read of a file by its text alone: `a.c` and `a.cpp` with one text got the same facts, though their names say C and C++. Now by name and text.
- **What the second reader found in T-0022**, repaired with a test each (see ADR 0132): a block with a script and a test in C++ was no longer built and its failing test said "none found", in
  projects with C++ alone too; a failing test in C++ was hidden by a passing one in Python of the same block; `print('40 passed')` in a test made its block pass; skipped tests and a test that ends
  the program counted as passed; `ctest; echo done` as `[test] command` passed for every block; `karkas run` did not find an entry block in Python.
- **And what it found in those repairs**, a test each: a passing Python test failed when a program it started left its last line open; one skipped `subTest` skipped the whole test; a header among
  the test data tied a Python block to the C++ build; `ctest 2>&1 | tail -5` passed for every block; `karkas done` said DONE of a block nobody had tested; the runner of plain Python tests never
  called `setUpClass` and let async tests pass unrun; an index written just before the repair of the index lost the names (its version is 5 now); `karkas code <block> <name>` did not find functions its
  own list named (T-0044); `blocks/` closed to the reader was "0 blocks, 0 errors" (T-0043). Left open: T-0046, T-0047.
- **A third reader** found more, a test each: `ctest -j$(nproc)` and `bash -lc "ctest"` still passed for every block; a Python project whose tests are all skipped was DONE; `setUpClass` ran once for each
  test; `karkas code` left out an overload whose head is written oddly.

## What the project's own build says (2027-01-02, ADR 0133, C-0154, C-0155)

- New block `analysis.commands`: `compile_commands.json` is read once for the analysis, the import and the check of single files. From it come the language of a file, and of a header through the files
  that include it, the file an `#include` means, and the macros that help where the parser loses its way. No branch of an `#if` is hidden by a `-D`. Without the file, or with a broken or an old
  one, everything is as before; the entries of a broken file with a wrong type in them ended the program.
- Measured on four projects, imported whole, without the list and with it: libgit2 (538 files) 2315 includes of project files found, with it 2473; curl (722) 2415 and 2640; leveldb and zstd no
  difference. No include that was found is lost, no definition is lost, the findings of `karkas check` are the same. Held against `gcc -MM` in 379 commands, which reach files of these projects 17 478
  times: missed was one header that an assembler file includes, and what a unity file brings, which is read since.
- Reading the list and following the includes takes 70 to 90 ms for 1300 files and 1.3 MB of commands with optimisation, and 8 to 24 ms when asked again in the same program. When a list appears,
  only headers whose language it tells, and files with macros that count, are read again.
- A unity build and files a build makes (moc) bring the files of the project they include.
- **What the third reader found here**, a test each (see ADR 0133): a correct list lost the link to a header the build passes on as a link, a copy or an include; a macro hid calls; a list with a macro
  of its own for each file took more than 100 s at each check; a fifo in the list held the check for ever.

## Karkas and clangd on the same files (2027-01-02)

- `bench/clangd/compare.py`, a tool for the work on the reader and no part of the program: functions, types and calls of Karkas beside those of clangd, sorted by kind of difference.
- Functions clangd knows and Karkas does not: leveldb and zstd 0 of 2954, curl 3 of 3013, libgit2 13 of 4547, 14 headers of Boost and fmt 126 of 2642. Not counted there: 162 functions of zstd and libgit2
  whose names a macro puts together. Karkas in turn reads the branches of an `#if` that a configuration switches off, which clangd does not show.
- The losses have nine causes, among them a member template with parameters written as macros, `friend` functions with their body in the class, `(std::max)(a, b)` and `std::string s(trim(x));`. None
  is repaired yet.

## Version 0.5.1 (2027-01-02)

- The number is the user's word. New since 0.5.0: Karkas as the tool of an ordinary chat (ADR 0122, 0123, 0126, 0128 to 0131), a project you already have as one box (ADR 0124), the blocks of the library
  say what they need (ADR 0125, 0127), blocks in other languages beside C++ (ADR 0132), what the project's own build says (ADR 0133), and the repairs T-0017 to T-0045.
- The Windows build with its tests found what Linux hides: a file of tests that did not compile there; the first snapshots of two chats at once replaced one file and stopped each other, so the lock
  is taken before anything is written; code nested 20000 deep ended the program, which has the stack of Linux now, 8 MB instead of 2; a build list written twice within a second was not read again,
  since the time of a file is known to the second there.
- A card of the shop may say who wrote a variant of its code, `variant python.redis by bob`, where that is not the author of the block. Nothing writes the line yet; this version reads it, so that it
  takes the blocks others will add to (an older one refuses a card with a line it does not know).

## Version 0.5.2 (2027-01-03)

- **Releases are built on machines of GitHub** (ADR 0134): Linux and a real Windows at the same time, all tests on both, the packages into a draft.
- **What the first run there found.** Linux: 2705 of 2711 passed, Windows 2511 of 2536. Most of the 31 were tests that took one shell, one pytest or one make for all; these were faults of the program:
  - with pytest installed a test that imports from the root of the project failed, without pytest it passed: now it is found in both cases;
  - of a test that failed under pytest its code was shown and not the reason, when the code was long;
  - on Windows the tests of blocks in JavaScript could not be listed or measured (node takes an address there, no path), `karkas team` refused the work of a member whose git writes `\r\n`, a script named as
    `run_command` was opened by the script host of Windows instead of node, each write into a folder nobody watches read the whole project again, and the copies of `karkas team`, `check --base` and the
    trials stayed on the disk, since git keeps files there that may only be read (`base::remove_tree`, C-0157);
  - without bubblewrap `karkas shop try` tried to start it instead of saying that there is none.
- **A variant of somebody else's block** (ADR 0135, C-0156): `karkas shop variant <block> <variant>` begins it, `karkas shop send` refuses more than the variant, the signature says who adds what. The
  site has taken such blocks since 2027-01-03.
