<p align="center">
  <img src="docs/media/logo.png" width="140" alt="Karkas icon">
</p>

<h1 align="center">Karkas</h1>

<p align="center">
  <b>An IDE where a project is a tree of blocks, and AI agents write the code inside them.</b><br>
  The schema comes first, the code follows it, and a program, not a model, checks that they agree.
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
  <a href="docs/gui.md">Manual of the window</a> ·
  <a href="docs/SPEC.txt">Specification (RU)</a>
</p>

## Why

AI coding agents learn a project anew for every task: they search files, read code and work out what belongs to what
before they even start. The cost grows with the project, one expensive model does almost everything, and what it has
understood is lost with the session. A person, above all one who does not program, gets a black box.

Karkas («каркас», *a frame, a skeleton*) keeps that understanding in the project. **From the first day a project is
designed and kept as a schema:** a tree of blocks joined by typed links. Each block is a folder with a short card, its
interface, its code and its tests.

- A strong model, the orchestrator, sees **only the schema**, never the code.
- Cheap models work **inside one block each** and see no more of its neighbours than their interfaces.
- They talk in short **tickets** that are added to, never rewritten.
- What an algorithm can do is done **without AI**: the index, the checks, the comparison of code and schema, the layout
  of the picture, builds and tests.

The card of a block, in the language KSL:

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

## What it does

### The schema

- **You decide the structure.** What an AI wants to add, join or remove is a change (`C-0012`) drawn over the blocks.
  Nothing is written until you approve it.
- **Design mode**: draw the blocks and links you want, and the architect builds the level from the sketch.
- **Existing code** is cut into blocks where it lies: C/C++, Python, JavaScript/TypeScript, Go, Rust, Java, Kotlin, C#,
  shell, Lua, Ruby, PHP and others, 28 languages in all. The files stay in their places, the cards point at them.
- **Drift**: `karkas check` finds where the code no longer does what the cards say. On a pull request it says what the
  change brought ([GitHub Action](docs/github-action.md)).
- **What if?** `karkas query removal_impact <block>` tries a removal without doing it: the links it cuts, the code that
  still uses the block, the change that would do it.

### The agents

- **Any AI**: a key (Anthropic, OpenAI, Gemini, DeepSeek, OpenRouter), a local server (Ollama, LM Studio, llama.cpp) or a
  client on your subscription (Claude Code, Cursor, Codex CLI, Gemini CLI, Antigravity, VS Code). Each level and each block may
  have its own. When a cheap model fails, a stronger one takes over. The cost is counted by role and by ticket.
- **The chat is your AI, and it has Karkas**: ask how the project works, talk an idea over, then say "do it". It gives
  the agents the work and tells what came of it. A greeting or a question starts nothing
  ([ADR 0098](docs/adr/0098-the-chat-is-an-assistant.md)).
- **A ticket finishes by itself**: the project is built before the first agent, so nobody answers for what was broken before,
  and the work closes only after the whole project builds and its tests pass ([ADR 0085](docs/adr/0085-tickets-finish-by-themselves.md)).
- **A repair is tried by somebody else**: the ticket of a bug closes only after another agent has tried to break the repair
  and could not ([ADR 0100](docs/adr/0100-checks-run-to-their-end-and-a-repair-is-tried-by-another.md)).
- **The designer** looks at screenshots of the finished page or program and sends back what is wrong with the picture. The
  chat switches the designer and the tester off for work that does not need them
  ([ADR 0093](docs/adr/0093-the-designer-and-agents-switched-off.md)).
- **MCP server** (`karkas mcp`): your own AI client gets the schema, the checks and the proposals of changes as tools, and can take
  the turns of Karkas's agents.

### A library of ready blocks

Sign-in, sessions, permissions, a cache, a job queue, retries, search, undo, settings and others: 28 blocks and 4 kits (a web
service, a worker, a desktop editor, a game). Each comes with its guarantees, with code in C++, Python and JavaScript (passwords in the
last two), and with tests that were measured: how many small wrong changes of the code do they notice?

- **Describe the block you need**, in a few words or line by line, by its functions and guarantees. Each line is answered at once
  and without a model. A model reads the library for you only when you ask it to.
- **Choose the variant**: the language, and what the code stands on. On SQLite a cache, a job queue, sessions and three
  more survive a restart; passwords also come on Argon2id.
- **New blocks come from the internet** when you ask for them: `karkas library update`, or the small arrows over the list of the library. The catalogue is
  signed and every block is checked against it. The blocks lie on your computer and need no network after that
  ([ADR 0105](docs/adr/0105-the-library-in-the-internet.md)). Every block passes a moderator before anybody gets it
  ([ADR 0107](docs/adr/0107-a-moderator-stands-before-the-library.md)).
- A block comes into the project as a change you approve, and nobody is paid to write it again. Your own blocks make a library of
  your own ([ADR 0096](docs/adr/0096-the-shop-of-nodes.md), [ADR 0103](docs/adr/0103-the-library-of-ready-blocks.md)).

### What a block guarantees

A block can be divided into small parts, and each part says what it guarantees in claims that a program can compare. A task finds its
place by them before any code is read. After a change only the part that changed is read again, and the formula of the block
is put together from its parts without a model. `karkas spec mutants` changes the code in small wrong ways to see whether
the tests behind a guarantee notice, and `karkas spec review` tells a change by what it guarantees differently
([ADR 0095](docs/adr/0095-formulas-of-parts.md)). A small model of your own may write the formulas ([docs/own-model.md](docs/own-model.md)).

### The window

- Levels open like folders, or all of them in place. Lines go around the blocks, and a block under the pointer lights only its
  own links.
- The inspector of a block has four tabs: its files, its guarantees and ports, what the agents are told about it, its card.
- Tickets, agents, builds and tests, costs, problems, the running program and a terminal stand in one panel. Files open in tabs,
  and a panel can be a window of its own.
- One search finds blocks, functions, notes and commands. Seven themes, each dark and light, and your own keys for every tool.
- **Notes mode**: a folder of Markdown files as a graph of `[[links]]`, with tables, code and pictures.
- English and Russian. The manual: [docs/gui.md](docs/gui.md), also inside the program.

### Few tokens

- `karkas now` tells a new chat where the work stands in at most 3 KB, and a hook puts it into every chat of Claude Code.
- `karkas code <block> <function>` gives one function instead of a file. `karkas fix` repairs simple errors. `karkas chat`
  shows what the chats of a project cost. None of them asks a model.
- Outside C/C++, a project of up to 12 blocks and 200 KB of code is the work of one session: one agent writes all of it
  ([ADR 0092](docs/adr/0092-a-small-project-is-one-session.md)).

### Together

- **Pins**: standing instructions on a block for every agent that works there.
- **Team mode through git**: blocks belong to people, who leave remarks and ask each other for changes.

## Screenshots

| | |
|---|---|
| ![The schema of a project and the inspector of a block](docs/media/02-schema.png) | ![The level of a group and the card of a block](docs/media/03-level.png) |
| A project and what one of its blocks guarantees | The level of a group and the card of a block |
| ![The library: a cache found by a few words](docs/media/10-library.png) | ![The library: a block described line by line](docs/media/11-wanted.png) |
| The library: "a cache that survives a restart" opens on SQLite | A block described line by line, and who has each line |
| ![A change proposed by an AI](docs/media/05-change.png) | ![All levels opened in place](docs/media/04-all-levels.png) |
| A change an AI proposes, waiting for approval | All levels opened in place |
| ![The light theme and the chat](docs/media/06-light.png) | ![A note and its rendering](docs/media/08-notes.png) |
| A light theme and the chat about the selected block | Notes mode: the text and its rendering side by side |

## Download

Alpha version **[v0.4.1](https://github.com/AbdurahmanTFX/Karkas/releases/tag/v0.4.1)**:

| Package | Linux x86-64 | Windows x86-64 |
|---|---|---|
| **Karkas**, the application: the window and the command line it runs | [karkas-gui-0.4.1-linux-x86_64.tar.gz](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.4.1/karkas-gui-0.4.1-linux-x86_64.tar.gz) | [karkas-gui-0.4.1-windows-x86_64.zip](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.4.1/karkas-gui-0.4.1-windows-x86_64.zip) |
| **karkas**, the command line alone | [karkas-cli-0.4.1-linux-x86_64.tar.gz](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.4.1/karkas-cli-0.4.1-linux-x86_64.tar.gz) | [karkas-cli-0.4.1-windows-x86_64.zip](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.4.1/karkas-cli-0.4.1-windows-x86_64.zip) |

**Linux**: glibc 2.38 or newer (Ubuntu 24.04, Fedora 39, Debian 13, Arch and later) with libcurl, SQLite 3 and OpenGL 3.3. Unpack and
run `./bin/karkas-gui`, or install it for yourself with a menu entry and the icon:

```sh
tar xf karkas-gui-0.4.1-linux-x86_64.tar.gz
cd karkas-gui-0.4.1-linux-x86_64
./install.sh            # into ~/.local;  sudo PREFIX=/usr/local ./install.sh for everyone
```

**Windows** 10/11: unpack and run `karkas-gui.exe`, with `karkas.exe` next to it. Each `.exe` is a single static file. The
Windows port is new and cross-compiled: an earlier version ran on a real Windows 11, this one was checked under wine only. Reports are
welcome.

## Quick start

In the window: Start page → New project, then tell the chat what the program shall do. Or in a terminal:

```sh
karkas init myproj --idea "a WAV mixer with effects"
cd myproj
karkas design          # the architect drafts the top level, then stops for you
karkas gui             # look at it, change the cards
karkas approve L0
karkas expand --all    # groups and interfaces, then it stops again
karkas approve api
karkas implement all   # testers and workers write the code
karkas test
```

**A project that exists already**: `karkas init .`, then `karkas import --dry-run` to see what would come of it, and
`karkas import`. In the window: New project → Import project.

**Connect an AI.** Karkas finds the keys, the local servers and the clients of your computer (in the window: Project → AI connections):

```sh
karkas ai                      # what there is
karkas ai use deepseek         # or openai, gemini, openrouter, ollama, lmstudio, anthropic
karkas ai connect claude       # or cursor, vscode, codex, gemini, agy, generic (.mcp.json)
karkas ai disconnect claude
```

Keys stay in the environment (`DEEPSEEK_API_KEY`, `OPENAI_API_KEY`, `ANTHROPIC_API_KEY`…), never in a file of the project.

**Every day:**

```sh
karkas talk "how does a frame get to the mixer?"    # the chat of the window in a terminal
karkas task "add a reverb effect"                   # work for the agents
karkas debug "the sound crackles"                   # a bug: they find the block by the schema
karkas library find "a cache that survives a restart"
karkas library take cache --base sqlite             # a change to approve: karkas approve C-0007
karkas library update                               # new blocks from the internet
karkas check                                        # do the cards and the code agree?
karkas now                                          # where the work stands
karkas cost --by role
```

**A model of its own for a level or a block**, in `karkas.toml` or in the window (Project → Who works where):

```toml
[models.local]                     # one more, beside strong, medium and cheap
provider    = "openai_compat"
model       = "qwen3-coder"
base_url    = "http://localhost:11434/v1"
api_key_env = "OLLAMA_API_KEY"     # the name of the variable, never the key

[levels]
0 = "strong"                       # the project: orchestrator and architect

[blocks]
"world.pickups" = "local"          # this block and everything inside
```

## Build from source

GCC 14+ or Clang 18+, CMake 3.29+, Ninja, SQLite 3 with FTS5, libcurl and OpenGL; if you like, ccache, mold and Graphviz. The other
libraries come from the system or are fetched at pinned versions.

```sh
cmake --preset dev && cmake --build --preset dev     # debug build with tests
ctest --preset dev                                   # 1969 tests
cmake --workflow --preset package-linux              # packages in build/package-linux/packages
cmake --workflow --preset package-windows            # the same for Windows (MinGW-w64)
```

Arch Linux: `sudo pacman -S cmake ninja gcc sqlite curl glfw`, and `mingw-w64-gcc wine` for the Windows build.

On Windows itself: Git for Windows and [MSYS2](https://www.msys2.org) with
`pacman -S --needed mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,python}`. Then in a command prompt:

```bat
set PATH=C:\msys64\ucrt64\bin;%PATH%
cmake --preset windows-native && cmake --build --preset windows-native
ctest --preset windows-native
cmake --preset package-windows-native && cmake --build --preset package-windows-native
```

MSVC is not supported ([ADR 0074](docs/adr/0074-building-on-windows.md)).

## Repository

Karkas is itself a project of Karkas: the folders of `src` are its blocks, each with a card, and `karkas check` compares them with the code.

```text
src/base        text, errors, files, processes, graphs, Markdown, embedded texts
src/project     a project as data: KSL, the schema, karkas.toml, tickets and the other records
src/analysis    what the code and the cards say: facts, the index, views, drift, layout
src/guarantees  what each part of a block guarantees: comparing, searching, assembling formulas
src/edit        changes made without a model: cards, interfaces, generation, import, notes, team
src/build       the target project built and tested, its failures read
src/shop        the library of ready blocks: finding one, taking it into a project, checking it
src/models      the AIs: APIs, command-line clients, cost, connection
src/agents      roles, tools, the engine from an idea to a closed ticket
src/apps        karkas (the command line), the MCP server, karkas-gui (the window)
tests/          integration tests, helpers, fixtures, golden files
templates/      prompts, templates of target projects, the ready blocks (in the program)
packaging/      icon, menu entry, install scripts, Windows resources
docs/           SPEC.txt (the specification, in Russian), adr/ (decisions), progress.md
```

## Status

Version 0.4.1 is an **alpha**: it works, but the formats and the window still change between versions. Linux is the main platform, the
Windows port is new. In a C++ project the tests of blocks in another language are not run yet. Parts of the documentation are in Russian.

## How it was made

Karkas is the author's project: the idea, the specification ([docs/SPEC.txt](docs/SPEC.txt)), the decisions
and the direction are **AbdurahmanTFX**'s. A large part of the code, the tests and the documentation was
written **with AI coding assistants, mainly Claude (Anthropic) through Claude Code**, working stage by stage
under the author's direction; commits made this way carry a `Co-Authored-By: Claude` line. The author set
every stage, checked the results on real projects, found and reported the bugs, and put a great deal of
personal time and effort into it. AI made the amount of code possible; the author made it the program it is.

## License

[GNU AGPL-3.0](LICENSE).
