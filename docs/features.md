# What Karkas can do

[Русская версия](features.ru.md) · [Back to the start](../README.md) · [Manual of the window](gui.md)

## The idea

AI coding agents learn a project anew for every task: they search files, read code and work out what belongs to what
before they even start. The cost grows with the project, one expensive model does almost everything, and what it has
understood is lost with the session. A person, above all one who does not program, gets a black box.

Karkas («каркас», *a frame, a skeleton*) keeps that understanding in the project. **From the first day a project is
designed and kept as a schema:** a tree of blocks joined by typed links. Each block is a folder with a short card, its
interface, its code and its tests.

- **Your AI does the work in its own chat** and reads the schema instead of the whole code: the card of a block, the interfaces of its
  neighbours, one function at a time.
- **Whether it is done a program says**, not the AI, and one step takes back what was done.
- Or the **agents of Karkas** do it: a strong model sees only the schema, cheap ones work inside one block each, and they talk in short
  tickets.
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

## The schema

- **You decide the structure.** What an AI wants to add, join or remove is a change (`C-0012`) drawn over the blocks.
  Nothing is written until you approve it.
- **Design mode**: draw the blocks and links you want, and the architect builds the level from the sketch.
- **Any language**: C/C++, Python, JavaScript/TypeScript, Go, Rust, Java, Kotlin, C#, shell, Lua, Ruby, PHP and others, 28 in all.
- **Drift**: `karkas check` finds where the code no longer does what the cards say. On a pull request it says what the
  change brought ([GitHub Action](github-action.md)).
- **What if?** `karkas query removal_impact <block>` tries a removal without doing it: the links it cuts, the code that
  still uses the block, the change that would do it.

## Your AI, and Karkas as its tool

A new project works this way ([ADR 0123](adr/0123-karkas-is-a-tool-of-an-ai.md)): Claude Code, Codex, Cursor or another client with
Karkas connected (`karkas ai connect claude`), no key, no models to choose.

- **It gets the schema, the checks and the ready blocks as tools**, and a short text that says how to work with them.
- **"Done" is looked at.** `karkas done`, for the AI `kk_done`, builds the project, runs the tests, starts the program for a few seconds and
  looks at its window. It names what holds the work: an error, a failing test, a function that is declared and written nowhere, a call that was
  there and is gone, an empty window. What was wrong before the task is not held against it.
- **It is not let go before.** In Claude Code a chat that changed the program and wants to end is sent back with the list, twice at most; then
  you are told what is missing. A question or an answer is never held up.
- **Roles for its subagents** ([ADR 0126](adr/0126-roles-for-subagents.md)). `kk_brief` gives a whole order: architect, worker, tester, checker who
  tries to break the work, finder of a cause, designer, with all that Karkas knows about the block. A project adds its own in
  `.karkas/roles/<name>.md`, on top of one of these. In Claude Code they are subagents by themselves. Your AI decides whom it starts, and on
  which model.
- **The way back.** The project is kept before each message ([ADR 0122](adr/0122-snapshots-before-each-task.md)), the last 20 times, outside of
  the project and without git. `karkas undo` brings it back, a second one goes one message further.
- **You watch it**: blocks that change now have a yellow dot on the schema, those the check names a red edge.

`karkas mode api` or `karkas mode mcp` gives the work to the agents of Karkas instead. A project made before this version keeps them.

## A project you already have

A change in old code touches one place in most cases, so a map of all of it is made for nothing. Karkas takes it in as it is
([ADR 0124](adr/0124-code-nobody-has-cut-is-a-box.md)):

- **Your code is one box** on the schema, the libraries of others are closed ones. Nothing inside is judged, no file moves. zstd, 194 files, takes
  less than a second. Opened, the box is a map of its folders; a symptom leads your AI to the file and the function in it.
- **A piece is cut out when a task needs it** (`karkas cut`, for the AI `kk_cut`). Karkas names what crosses its border: who calls it, what it
  calls, which variables, files and functions both sides share.
- **The border gets a test first**, and it runs on the old and on the new code. When the piece behaves in another way than before, the work is
  not done, unless you say that it is meant so (`karkas accept`, or the button in the window).
- `karkas import --whole` cuts everything at once, as before. The agents of Karkas work that way.

## The agents

- **Any AI**: a key (Anthropic, OpenAI, Gemini, DeepSeek, OpenRouter), a local server (Ollama, LM Studio, llama.cpp) or a
  client on your subscription (Claude Code, Cursor, Codex CLI, Gemini CLI, Antigravity, VS Code). Each level and each block may
  have its own. When a cheap model fails, a stronger one takes over. The cost is counted by role and by ticket.
- **The chat is your AI, and it has Karkas**: ask how the project works, talk an idea over, then say "do it". It gives
  the agents the work and tells what came of it. A greeting or a question starts nothing
  ([ADR 0098](adr/0098-the-chat-is-an-assistant.md)).
- **A ticket finishes by itself**: the project is built before the first agent, so nobody answers for what was broken before,
  and the work closes only after the whole project builds and its tests pass ([ADR 0085](adr/0085-tickets-finish-by-themselves.md)).
- **A repair is tried by somebody else**: the ticket of a bug closes only after another agent has tried to break the repair
  and could not ([ADR 0100](adr/0100-checks-run-to-their-end-and-a-repair-is-tried-by-another.md)).
- **The designer** looks at screenshots of the finished page or program and sends back what is wrong with the picture. The
  chat switches the designer and the tester off for work that does not need them
  ([ADR 0093](adr/0093-the-designer-and-agents-switched-off.md)).
- **MCP server** (`karkas mcp`): your own AI client gets the schema, the checks and the proposals of changes as tools, and can take
  the turns of Karkas's agents.

## A library of ready blocks

Sign-in, sessions, permissions, a cache, a job queue, retries, search, undo, settings, a table for a page and others: 31 blocks and 4 kits (a
web service, a worker, a desktop editor, a game). Each comes with its guarantees, with code in C++, Python and JavaScript (passwords in
the last two, the table in JavaScript, plain or with React), and with tests that were measured: how many small wrong changes of the code do they notice?

- **Describe the block you need**, in a few words or line by line, by its functions and guarantees. Each line is answered at once
  and without a model. A model reads the library for you only when you ask it to.
- **An AI finds them too**: the chat, the architect that designs your project, and an AI client of your own through MCP. While you are
  signed in they search the library as it is in the internet now, not only what this computer has, and say which of the two it was
  ([ADR 0118](adr/0118-an-ai-searches-the-library-of-the-internet.md)).
- **Choose the variant**: the language, and what the code stands on. On SQLite a cache, a job queue, sessions and three
  more survive a restart; passwords also come on Argon2id.
- **The blocks come from the internet**, none is built into the program. In the window the library opens after you sign in with GitHub or Google, and the first look brings the blocks;
  later the small arrows over the list bring what is new, in a terminal `karkas library update` does. The catalogue is
  signed and every block is checked against it. The blocks lie on your computer and need no network after that
  ([ADR 0105](adr/0105-the-library-in-the-internet.md)). Every block is one zip. A moderator
  downloads it and reads it, the owner of the library signs it, then everybody gets it. All of them can be searched and read on
  [the site of the library](https://karkas-library.abdurahmanilahunov.workers.dev), and a block of your own is handed in there or from the window
  ([ADR 0107](adr/0107-a-moderator-stands-before-the-library.md), [ADR 0117](adr/0117-a-block-travels-as-a-zip.md)).
- **What it needs is on its card**: each library from outside with one version and its licence, and what lies inside of an answer. Code whose
  library asks something of your program is not offered. A new version comes out only when the blocks that take it still work with it, and
  `karkas shop unused` names the functions your project never calls ([ADR 0125](adr/0125-what-a-ready-block-needs-is-said.md),
  [how a block is made](library.md)).
- A block comes into the project as a change you approve, and nobody is paid to write it again. Your own blocks make a library of
  your own ([ADR 0096](adr/0096-the-shop-of-nodes.md), [ADR 0103](adr/0103-the-library-of-ready-blocks.md)).

## What a block guarantees

A block can be divided into small parts, and each part says what it guarantees in claims that a program can compare. A task finds its
place by them before any code is read. After a change only the part that changed is read again, and the formula of the block
is put together from its parts without a model. `karkas spec mutants` changes the code in small wrong ways to see whether
the tests behind a guarantee notice, and `karkas spec review` tells a change by what it guarantees differently
([ADR 0095](adr/0095-formulas-of-parts.md)). A small model of your own may write the formulas ([docs/own-model.md](own-model.md)).

## The window

- Levels open like folders, or all of them in place. Lines go around the blocks, and a block under the pointer lights only its
  own links.
- The inspector of a block has four tabs: its files, its guarantees and ports, what the agents are told about it, its card.
- Tickets, agents, builds and tests, costs, problems, the running program and a terminal stand in one panel. Files open in tabs,
  and a panel can be a window of its own.
- One search finds blocks, functions, notes and commands. Seven themes, each dark and light, and your own keys for every tool.
- **Notes mode**: a folder of Markdown files as a graph of `[[links]]`, with tables, code and pictures.
- English and Russian. The manual: [docs/gui.md](gui.md), also inside the program.

## Few tokens

- `karkas now` tells a new chat where the work stands in at most 3 KB, and a hook puts it into every chat of Claude Code.
- `karkas code <block> <function>` gives one function instead of a file. `karkas fix` repairs simple errors. `karkas chat`
  shows what the chats of a project cost. None of them asks a model.
- Outside C/C++, a project of up to 12 blocks and 200 KB of code is the work of one session: one agent writes all of it
  ([ADR 0092](adr/0092-a-small-project-is-one-session.md)).

## Together

- **Pins**: standing instructions on a block for every agent that works there.
- **Team mode through git**: blocks belong to people, who leave remarks and ask each other for changes.

## In a terminal

**Every day:**

```sh
karkas ai connect claude                            # your AI gets Karkas as its tool
karkas done                                         # is it done, and what is missing?
karkas undo                                         # as it was before the last message to your AI
karkas snapshot "before the big change"             # keep the project now
```

With the agents of Karkas:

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

## Screenshots

| | |
|---|---|
| ![The schema of a project and the inspector of a block](media/02-schema.png) | ![The level of a group and the card of a block](media/03-level.png) |
| A project and what one of its blocks guarantees | The level of a group and the card of a block |
| ![The library: a cache found by a few words](media/10-library.png) | ![The library: a block described line by line](media/11-wanted.png) |
| The library: "a cache that survives a restart" opens on SQLite | A block described line by line, and who has each line |
| ![A change proposed by an AI](media/05-change.png) | ![All levels opened in place](media/04-all-levels.png) |
| A change an AI proposes, waiting for approval | All levels opened in place |
| ![The light theme and the chat](media/06-light.png) | ![A note and its rendering](media/08-notes.png) |
| A light theme and the chat about the selected block | Notes mode: the text and its rendering side by side |
