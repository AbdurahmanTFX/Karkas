<p align="center">
  <img src="docs/media/logo.png" width="140" alt="Karkas icon">
</p>

<h1 align="center">Karkas</h1>

<p align="center">
  <b>A schema-first IDE: your project is a hierarchy of blocks, AI agents write the code inside them.</b><br>
  Deterministic index, drift control, tickets, an MCP server for Claude Code, a node-graph GUI.
</p>

<p align="center">
  <a href="https://github.com/AbdurahmanTFX/Karkas/releases/latest"><img src="https://img.shields.io/github/v/release/AbdurahmanTFX/Karkas?label=alpha" alt="Alpha version"></a>
  <img src="https://img.shields.io/badge/C%2B%2B-23-blue" alt="C++23">
  <img src="https://img.shields.io/badge/platforms-Linux%20%7C%20Windows-lightgrey" alt="Linux | Windows">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-green" alt="AGPL-3.0"></a>
  <a href="https://m8ven.ai/mcp/abdurahmantfx-karkas-wvxva9?s=readme"><img src="https://m8ven.ai/badge/mcp/abdurahmantfx-karkas-wvxva9?v=b5c516e707dda52992478b88c06f6bca" alt="M8ven Score"></a>
</p>

<p align="center">
  <a href="README.ru.md">Русская версия</a> ·
  <a href="https://github.com/AbdurahmanTFX/Karkas/releases/latest">Download</a> ·
  <a href="docs/SPEC.txt">Specification (RU)</a>
</p>

![Karkas demo](docs/media/karkas-demo.gif)

<p align="center"><i>Full video (1080p, 99 s): <a href="https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.3.2/karkas-demo.mp4">karkas-demo.mp4</a></i></p>

<!-- **Security and trust:**[![M8ven Score](https://m8ven.ai/badge/mcp/abdurahmantfx-karkas-wvxva9?v=b5c516e707dda52992478b88c06f6bca)](https://m8ven.ai/mcp/abdurahmantfx-karkas-wvxva9?s=readme) -->

## Why

AI coding agents re-learn a project on every task: they search files, read code and rebuild its structure
before they even start. The cost grows with the project, one expensive model does almost everything, and the
knowledge is lost between sessions. A person — especially a non-programmer — gets a black box.

Karkas («каркас» — *a frame, a skeleton*) turns this around. **The project is designed and kept as a schema
from day one:** a tree of blocks (block → sub-blocks → … → leaves) joined by typed links. Each block is a
folder with a short card in the KSL language, its interface (in C++ a real header), its code and its tests.

- A strong model (the orchestrator) sees **only the schema**, never the code.
- Cheap models work **inside one block each**, in an isolated context.
- They talk through short structured **tickets** that are extended, never rewritten.
- Everything an algorithm can do is done **without AI**: the index, the checks, drift between the schema and
  the code, the picture, the test runs, the history.

A block card looks like this:

```text
@block mix
purpose mix N tracks with per-track gain, clip-safe
kind    leaf
thread  main
est     S
in      in Frame[] from=dsp.chain:out link=data
out     out Frame[]
fn      set_track_gain(size_t, float) -> void
use     shared.types
inv     output samples stay within [-1, 1]
inv     a single track with gain 1.0 passes through unchanged
```

## Features

**Schema and agents**
- KSL cards per block; links of kinds `data`, `event`, `call`, `use`; contracts become interfaces and tests.
- Agents by role (architect, testers, workers, orchestrator) with model routing per level and per block and
  escalation to a stronger model on failure; any Anthropic or OpenAI-compatible API (e.g. a local Ollama).
- Tickets, schema change proposals (`C-NNNN`) that a human approves, cost accounting per role and ticket.
- **A ticket finishes by itself**: the project is built before the first agent, so nobody answers for what was broken
  before; one repair agent takes a broken build across all blocks; work closes only after the whole project builds. A quota
  that resets within six hours is waited for ([ADR 0085](docs/adr/0085-tickets-finish-by-themselves.md)). Tests run as long as they need, and the
  ticket of a bug closes only after another agent has tried to break the repair ([ADR 0100](docs/adr/0100-checks-run-to-their-end-and-a-repair-is-tried-by-another.md)).
- **MCP server** (`karkas mcp`): Claude Code on a subscription gets the schema, the method, the checks and the
  change proposals as tools. Connected clients can take the turns of Karkas's agents by themselves, and API and MCP AIs can be
  mixed per level or block.
- **Not only C++**: web pages, Python, Rust, Go and others. There a block keeps its files in its own folder, without `api/`
  ([ADR 0086](docs/adr/0086-projects-outside-cpp-and-errors-that-end-a-run.md)).
- **A small project is one session's work**: outside C/C++, up to 12 blocks and 200 KB of code one agent writes and changes all of it, and is
  asked for a test that runs the real blocks together; beyond that every block has its own
  ([ADR 0092](docs/adr/0092-a-small-project-is-one-session.md)).
- **Formulas of the parts** (`karkas spec`): a block is divided into small parts, and each says what it guarantees in claims a program
  can compare. A task finds its place by them before any code is read; after a change only the part that changed is read again, and the
  block puts its own formula together from its parts without a model. Tests that notice small wrong changes stand behind a guarantee, and
  `karkas spec review` tells a change by what it guarantees differently ([ADR 0095](docs/adr/0095-formulas-of-parts.md)).
- **A small model of your own** may write these formulas: Karkas makes the lessons for it out of the ones that were checked, holds its answers to a
  schema, and takes it only when a measurement shows that the search finds as much for a third of the price
  ([docs/own-model.md](docs/own-model.md)).
- **A library of ready blocks** (`karkas shop`, the tab "Library"): a cache, a login, sessions, a job queue, undo and others, each with its guarantees,
  code in C++, Python and JavaScript, some of them also on SQLite or Argon2id, and tests that were measured by small wrong changes. Describe the
  block you need, in a few words or by its functions and guarantees: the program answers each line without a model, and a model reads the library
  for you when you ask it to. A block comes into a new project as a change you approve; nobody is paid to write it again. Your own blocks make a
  library of your own ([ADR 0096](docs/adr/0096-the-shop-of-nodes.md), [ADR 0103](docs/adr/0103-the-library-of-ready-blocks.md)).
- **Pins**: standing instructions on a block or the project for every agent that works there.
- **Team mode through git**: blocks assigned to people, remarks and requests between them.
- Import of existing code in any of 28 languages (C/C++, Python, JS/TS, Go, Rust, Java, Kotlin, C#, shell, Lua,
  Ruby, PHP, ...; `lang cpp python bash` in project.ksl): the files stay where they are, the cards point at them.
  C/C++, TypeScript, Rust and Java are analyzed with tree-sitter (ADR 0067), the other languages by deterministic lexical
  rules (ADR 0051).

**Deterministic core**
- SQLite (FTS5) index with live file watching, schema queries (`children`, `path`, `dependents`, `drift`…).
- Drift control: tree-sitter analysis finds where the code no longer matches the schema.
- **Pull requests**: `karkas check --base origin/main` shows what a change brought (new and fixed issues, blocks,
  card lines and links); a GitHub Action posts it as a comment ([docs/github-action.md](docs/github-action.md)).
- `kk_removal_impact` / `karkas query removal_impact <block>`: a dry run of removing a block or a link — the links
  cut, the code outside that still uses it, the new issues and the change diff.
- Generated CMake, mocks and probes; builds and tests through CMake/CTest, or the project's own commands, with compressed logs.
- **Fewer tokens**: `karkas now` tells a new chat where the work stands, `karkas code` gives one function instead of a file,
  `karkas fix` repairs simple errors, all without a model; `karkas chat` shows what the chats of a project cost.

**GUI** (Dear ImGui + imgui-node-editor)
- Navigate levels like folders; hover a block to see only its links; open every group in place ("All levels")
  with lines routed around the blocks.
- **Arrange**: a layered layout with few crossings and orthogonal line routes; lines with right angles.
- Inspector with the card, ports, guarantees and files; panels for tickets, agents, builds, costs and
  problems; a Run tab for the project's program.
- **Schema changes on the schema**: what an AI proposes is drawn over the blocks, and nothing is written until
  you approve it.
- **Design mode**: draw the blocks and links you want, and the architect builds the level from the sketch.
- **The chat is your AI, and it has Karkas**: ask how the project works, talk an idea over, then say "do it", and it gives the
  agents the work and tells what came of it. A greeting or a question starts nothing. Select one or several blocks, and
  the work stays inside them ([ADR 0098](docs/adr/0098-the-chat-is-an-assistant.md)).
- A terminal in the bottom panel; files and cards open in tabs; a panel can be sent out as a window of its own.
- The menu Project: what the project is, its build, run and test commands, its AI.
- One search for blocks, functions, notes and commands; a start page with your projects and notes.
- Seven themes, each dark and light; windows and panels resized by a corner; your own keys for any tool.
- Locked mouse mode (look and select only) and "Schema only", the schema on the whole window.
- **Notes mode**: a knowledge base as a graph of Markdown notes — `[[links]]`, rendering with tables and code,
  images by drag-and-drop or Ctrl+V, an AI assistant that proposes edits for you to approve.
- English and Russian interface. The manual of the window: [docs/gui.md](docs/gui.md).

## Screenshots

| | |
|---|---|
| ![Schema and inspector](docs/media/02-schema.png) | ![A group's level](docs/media/03-level.png) |
| The schema of a project and a block's card | The level of a group |
| ![A proposed change](docs/media/05-change.png) | ![All levels](docs/media/04-all-levels.png) |
| A change proposed by an AI, waiting for approval | All levels: groups opened in place, routed lines |
| ![Light theme and the chat](docs/media/06-light.png) | ![Start page](docs/media/01-start.png) |
| A light theme, the chat about the selected block | The start page |
| ![Notes](docs/media/07-notes.png) | ![Notes editor](docs/media/08-notes-editor.png) |
| Notes mode: every topic opened, a note in the inspector | A note's text and its rendering side by side |

<details>
<summary>The Windows build, running under wine</summary>

![Windows build under wine](docs/media/09-windows-wine.png)
</details>

## Download

Alpha version **[v0.3.2](https://github.com/AbdurahmanTFX/Karkas/releases/tag/v0.3.2)**:

| Package | Linux x86-64 | Windows x86-64 |
|---|---|---|
| **Karkas** — the application (the window and the CLI it runs) | [karkas-gui-0.3.2-linux-x86_64.tar.gz](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.3.2/karkas-gui-0.3.2-linux-x86_64.tar.gz) | [karkas-gui-0.3.2-windows-x86_64.zip](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.3.2/karkas-gui-0.3.2-windows-x86_64.zip) |
| **karkas** — the command line alone | [karkas-cli-0.3.2-linux-x86_64.tar.gz](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.3.2/karkas-cli-0.3.2-linux-x86_64.tar.gz) | [karkas-cli-0.3.2-windows-x86_64.zip](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.3.2/karkas-cli-0.3.2-windows-x86_64.zip) |

**Linux** — glibc 2.38 or newer (Ubuntu 24.04, Fedora 39, Debian 13, Arch…) with libcurl, SQLite 3 and
OpenGL 3.3. Unpack and run `./bin/karkas-gui`, or install it for yourself with a menu entry and the icon:

```sh
tar xf karkas-gui-0.3.2-linux-x86_64.tar.gz
cd karkas-gui-0.3.2-linux-x86_64
./install.sh            # into ~/.local;  sudo PREFIX=/usr/local ./install.sh for everyone
```

**Windows** 10/11 — unpack and run `karkas-gui.exe` (keep `karkas.exe` next to it). Each `.exe` is a single
static file. The Windows port is new: it is cross-compiled with MinGW-w64. An earlier build ran on a real
Windows 11, this version was checked under wine only — reports are welcome.

Agents work with **any AI** — via API (`DEEPSEEK_API_KEY`, `OPENAI_API_KEY`, `GEMINI_API_KEY`,
`OPENROUTER_API_KEY`, `ANTHROPIC_API_KEY`, local Ollama / LM Studio / llama.cpp, or any OpenAI-compatible
endpoint) or via MCP (Antigravity, Cursor, VS Code, Codex CLI, Gemini CLI, Claude Code, or any `.mcp.json`
client). Karkas discovers installed AI tools, local servers and API keys automatically (`karkas ai` or
**Project → AI connections** in the GUI).

## Quick start

```sh
karkas init myproj --idea "a WAV mixer with effects"   # project.ksl, karkas.toml, .karkas/
cd myproj
karkas design          # the architect drafts the top level, then stops for you
karkas gui             # look at it, edit the cards
karkas approve L0
karkas expand --all    # groups and interfaces, then stops again
karkas approve api     # freeze, generate CMake, skeletons and mocks (C/C++ only)
karkas implement all   # testers and workers write the code
karkas test
```

An existing project: `karkas init .`, then `karkas import --dry-run` and `karkas import` — the code is cut
into blocks by folders and file pairs, your own CMakeLists.txt stays as it is. In the window: New project →
Import project.

Connect any API provider or MCP client automatically:

```sh
karkas ai                           # list detected API keys, local servers (Ollama, LM Studio...) and MCP clients
karkas ai use deepseek              # or openai, gemini, openrouter, ollama, lmstudio, anthropic...
karkas ai connect agy               # or cursor, vscode, codex, gemini, claude, generic (.mcp.json)
karkas ai disconnect agy            # takes it out again, with its [models.mcp_agy]
karkas ai disconnect deepseek       # an API too: its [models.*] leave the project
```

`karkas init` writes `AGENTS.md` for all coding agents (`CLAUDE.md` and `.claude/agents/` are added only when
Claude Code is installed) and configures models from any detected provider automatically.

`karkas now` says where the work stands in at most 3 KB: goal, state, open tickets, decisions, what was tried, the next
step, the blocks. The program makes it without a model. `karkas ai connect claude` adds a hook that puts it into each new
chat of Claude Code, so a chat can be cleared after a task and nothing is lost; other clients call the tool `kk_now`.

The same command adds two more hooks, because a chat sends all of itself again with every step: one says at the end of an
answer that the chat has passed `[limits] chat_tokens` (100K) and a new one is cheaper, the other has big code files read in
pieces (`karkas code <block> <function>`, tool `kk_code`). `karkas chat` shows what the chats of this project cost, and
`--chat-model sonnet` sets the model they start with. `karkas fix` repairs simple errors without a model.

`karkas talk "how does a frame get to the mixer?"` is the chat of the window in a terminal: the AI answers, and gives the
agents what you ask it to have done. It goes on from what was said before, there or here.

Everyday commands: `karkas task "add a reverb effect"`, `karkas debug "the sound crackles"`,
`karkas ticket list`, `karkas change list`, `karkas check`, `karkas query path io.reader mix`,
`karkas cost --by role`. A notes project is created in the window: the start page → Notes → New notes.

## Build from source

Requirements: GCC 14+ or Clang 18+, CMake 3.29+, Ninja; SQLite 3 (FTS5), libcurl, OpenGL; optional ccache,
mold, Graphviz. The other libraries (Dear ImGui, imgui-node-editor, GLFW, tree-sitter, spdlog, fmt, CLI11,
toml++, nlohmann/json, doctest…) come from the system or are fetched at pinned versions.

```sh
cmake --preset dev && cmake --build --preset dev     # debug build with tests
ctest --preset dev                                   # 1743 tests
cmake --workflow --preset package-linux              # packages in build/package-linux/packages
cmake --workflow --preset package-windows            # Windows packages, cross-compiled with MinGW-w64
```

Arch Linux: `sudo pacman -S cmake ninja gcc sqlite curl glfw` (and `mingw-w64-gcc wine` for the Windows
build). The Windows build can be tested on Linux: `cmake --preset windows && cmake --build --preset windows`,
then `wine build/windows/src/project/schema/kk_project_schema_tests.exe`.

On Windows itself: Git for Windows and [MSYS2](https://www.msys2.org) with
`pacman -S --needed mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,python}`. Then in a command prompt:

```bat
set PATH=C:\msys64\ucrt64\bin;%PATH%
cmake --preset windows-native && cmake --build --preset windows-native          # debug build with tests
ctest --preset windows-native
cmake --preset package-windows-native && cmake --build --preset package-windows-native   # zip packages
```

MSVC is not supported. See [ADR 0074](docs/adr/0074-building-on-windows.md).

## Repository

```text
src/base        text, errors, files, processes, graphs, Markdown, embedded texts
src/project     a project as data: KSL, the schema, karkas.toml, tickets and the other records
src/analysis    what the code and the cards say: tree-sitter facts, SQLite index, views, drift, layout
src/guarantees  what each part of a block guarantees: comparing, searching, assembling formulas (ADR 0095)
src/edit        changes made without a model: cards, api headers, generation, import, notes, team
src/build       the target project built and tested, its failures read
src/shop        the library of ready blocks: the catalogue, finding a described one, taking it into a project, checking it (ADR 0096, 0103)
src/models      the AIs: APIs, command-line clients, cost, connection, Karkas Hub
src/agents      roles, tools, the engine from an idea to a closed ticket
src/apps        karkas (the command line), the MCP server, karkas-gui (the window)
tests/          integration tests by group, test helpers, fixtures, golden files
templates/      prompts, target-project templates and the nodes of the shop (embedded into the binary)
packaging/      icon, .desktop entry, install scripts, Windows resources
docs/           SPEC.txt (the specification, in Russian), adr/ (decision records), progress.md
```

## Status

Version 0.3.2 is an **alpha**: it works, but the formats and the window still change between
versions. Linux is the main platform; the Windows port is new. The specification and the decision records are in
the repository; parts of the docs are in Russian.

## How it was made

Karkas is the author's project: the idea, the specification ([docs/SPEC.txt](docs/SPEC.txt)), the decisions
and the direction are **AbdurahmanTFX**'s. A large part of the code, the tests and the documentation was
written **with AI coding assistants — mainly Claude (Anthropic) through Claude Code** — working stage by stage
under the author's direction; commits made this way carry a `Co-Authored-By: Claude` line. The author set
every stage, checked the results on real projects, found and reported the bugs, and put a great deal of
personal time and effort into it. AI made the amount of code possible; the author made it the program it is.

## License

[GNU AGPL-3.0](LICENSE).
