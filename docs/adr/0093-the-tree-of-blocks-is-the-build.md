# 0093 — The tree of blocks is the build

Status: accepted, 2026-12-19 (replaces the layout of SPEC 6.1; amends 0029)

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

## What was not done

- No behaviour was changed: command line, MCP tools, file formats, the index and the texts are the same, and every test that existed runs.
- `docs/SPEC.txt` 6.1 keeps the old layout as history; this ADR is the layout in force.
