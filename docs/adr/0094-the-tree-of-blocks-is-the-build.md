# 0094 — The tree of blocks is the build

Status: accepted, 2026-12-19 (replaces the layout of SPEC 6.1; amends 0029)

The commits of this work call it ADR 0093 and its schema changes C-0008 to C-0010. The designer (ADR 0093, C-0008) was published first on
`nightly`; when it came into this branch, this ADR became 0094 and its changes C-0009 (the tree), C-0010 (one responsibility in each purpose)
and C-0011 (the window).

## Context

Karkas asks of every project a tree of small blocks with few explicit links, and did not keep to it itself. `karkas check` on its own tree: 14 blocks for
about 100,000 lines, 182 warnings. One block (`libs/agents`) held the tools, the steps, the sessions of clients, the benchmark and the build triage;
`Engine` was one class of 60 methods in one file of 5,300 lines; `libs/core` was used by everything and held whatever two others needed; ten blocks were linked by CMake
files that nobody compared with the cards. The measurements of ADR 0049 said the same in numbers: a change of a block reached 28% of the others.

What that costs is what Karkas says it costs: an agent (or a person) that works on one step of the engine has to read all of them.

## Decision

1. **One tree, `src/`**, and in it eight layers. A layer uses itself and the ones below, never one above:

   | layer | what it is |
   |---|---|
   | `base` | text, system, graphs, Markdown, embedded texts: nothing about Karkas in it |
   | `project` | the project as data: KSL, schema, settings, records |
   | `analysis` | what the code and the cards say, and where they disagree; reads only |
   | `edit` | changes of a project made without a model |
   | `build` | building and testing the target project, reading its failures |
   | `models` | the AIs: APIs, command-line clients, cost, connection |
   | `agents` | turns, tools, steps, tickets |
   | `apps` | `karkas`, the MCP server, `karkas-gui` |

   A leaf is a folder `src/<layer>/<leaf>/{block.ksl,CMakeLists.txt,include,src,tests}`. Its namespace is the layer's (`kk::project`, `kk::models`); `layout`, `hsgm`, `mcp`,
   `cli` and `gui` keep their names.
2. **The card is the build.** A leaf's library links what the `use` and `call` lines of its card name (`cmake/KarkasBlocks.cmake`); its CMakeLists.txt says only which libraries of
   others it needs. An include without a link in the card does not compile, so the cards cannot drift from the code in the one thing that matters most.
3. **The own project is checked by its own tests**: `integration/own schema` fails when `karkas check` has an error here or a block links a layer above it.
4. **The engine is steps over a desk.** `agents.engine.desk` holds what every step shares (project, index, agent runs, journal, budget); a step (worker, tester, architect, plan,
   ticket, approval) is a module of functions over it. `Engine` is the door for the applications: it starts steps and has no logic of its own.
5. **What two blocks need goes down, not sideways**: types that many speak (`models.types`, `agents.types`) and the facts of the code (`analysis.facts`) are blocks of kind `shared`;
   where only an interface is needed there is a function that makes it (`analysis::code_analyzer()`, `build::test_service()`, `models::mcp_bridge()`).
6. **The version of the analysis is the hash of its sources** (amends 0029, where a number had to be raised by hand): CMake gives it to `CodeAnalyzer::version()`, so an index made by
   another analysis is always made anew.
7. **A test lies in the lowest block that can run it.** A test that needs blocks its leaf does not link is a test of the one above, or of the whole: `tests/integration/`.
8. **The window is a group of blocks** (C-0011). `class Ui`, 10,000 lines in 12 files, is 17 leaves under `apps.gui`: `look` and `widgets` (shared: colours, fonts,
   words, keys, settings; rows, buttons, Markdown), `state` (what the panels share), `window` (the window of the system and the pace of frames), `canvas`, `pages`, the panels
   (`bottom`, `chat`, `console`, `editor`, `inspector`, `side`, `tiles`), `shell.frame` (menus, dialogs, status bar), `shell.program` (the command line and the loop of
   frames) and `work.model`, `work.sessions` (the threads behind the window). What a part asks of another goes through a function of `state`, not through its fields.
9. **A long function that does several things in a row is an object of steps.** Its shared state becomes the members, each step a method, and the function a line that runs
   it: the canvas of a frame (`Canvas::draw`, 2,270 lines), the layout of a part (`layout_part`, 464) and the routing around blocks (`route_around`, 233), the lexical reader
   (`analyze_lexical`, 357), the turns of an agent run (`AgentRunner::run`, 270), the loop of the window (`main` of karkas-gui, 493), the terminal's frame (348), the list of
   schema changes (256) and the MCP server's door (`Server::handle`, 251). Each was shown to do the same as before: outputs compared on many inputs (300 random graphs and
   200 routed pictures for the layout, the facts of 784 files in 21 languages for the lexical reader), all tests, and pictures of the window in 63 scripted states taken
   before and after: 41 the same in every pixel, the others different only where two runs of the old program differ as well (the clock in the
   list of tickets, the phase of the arrows that move along the lines and of dashed frames, the caret's blink). Tables (the list of MCP tools, the command line's options, the shapes of icons) stay one function: they are read, not followed.

## Numbers

| | before (2cef3a6) | after |
|---|---|---|
| blocks of the own schema | 14 | 81, in 8 layers |
| `karkas check` | 0 errors, 182 warnings | 0 errors, 21 warnings |
| tests | 892 | 903 |
| code files (without tests) / lines | 299 / 78,028 | 521 / 85,254 |
| files over 1,000 lines | 13, the largest 5,340 | 6, the largest 1,339 |
| functions over 150 lines | 51 | 34 |
| functions over 250 lines | 17, the largest 2,268 | 3, all tables, the largest 367 |
| `karkas hsgm propagation`: transitive / direct / self | 0.28 / 0.27 / 0.08 of 12 blocks | 0.31 / 0.14 / 0.01 of 68 blocks |

These are the numbers of the move alone. With the designer of `nightly` (ADR 0093) in the tree: 83 blocks, 924 tests, 22 warnings (its step has its tests in
`tests/integration/`, as the other steps: one D08 more).

The code grew by 9%: a header per leaf, include lists, the signatures and comments of the steps. A change that keeps its contract reaches half as many blocks as before
(direct 0.27 → 0.14). The transitive reach stays near 0.3: the `base` layer is used by everything, and a change of `base.text` can reach 67 of 68 blocks. That is
what a foundation is; it is why `base` holds nothing about Karkas.

## What is left

`karkas check` warns 21 times, and none of them is a drift of the code from the cards:

- D08 (13): leaves without contract tests. The steps of the engine (`agents.engine.design`, `desk`, `leaf`, `ticket`, `whole`) are tested through the engine in
  `tests/integration/`; the pages and panels of the window by the pictures of headless checks.
- D06 (5): `packaging/linux/glibc_compat.c` (linked into the package) and `templates/target/*` (the files generated projects start from) are no code of a block.
- D09 (3) in `src/apps/mcp/src/server.cpp`: the callbacks of `ServerOptions` (`o.pins(...)`, `o.propose_change(...)`, `o.model_for(...)`) are taken for calls of functions of
  the same name in other blocks. A false positive of the heuristic.

## Consequences

- An agent that works on one step reads one leaf and the api of its neighbours: the largest file is a fifth of the old engine, the largest function that is not a table
  is 242 lines (`check_ai_health`).
- A new include of another block does not compile until the card says `use` or `call`: the schema change comes first, as Karkas asks of every project.
- The analysis is versioned by its sources: changing any file of `src/analysis` rebuilds the index of every project once.

## What was not done

- No behaviour was changed: command line, MCP tools, file formats, the index, the texts and the pictures of the window are the same, and every test that existed runs.
- `docs/SPEC.txt` 6.1 keeps the old layout as history; this ADR is the layout in force.
