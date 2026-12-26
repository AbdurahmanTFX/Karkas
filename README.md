<p align="center">
  <img src="docs/media/logo.png" width="140" alt="Karkas icon">
</p>

<h1 align="center">Karkas</h1>

<p align="center">
  <b>An IDE where a project is a tree of blocks, and AI agents write the code inside them.</b>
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
  <a href="#start">Start</a> ·
  <a href="docs/features.md">Everything it can do</a> ·
  <a href="docs/gui.md">Manual of the window</a>
</p>

![The schema of a project and the inspector of a block](docs/media/02-schema.png)

AI agents study a project anew for every task, and you get code nobody has an overview of. Karkas keeps the overview in the project
itself: a schema of blocks joined by links. You see it as a picture, the AI reads it instead of the whole code, and a program checks that
the code still does what the schema says.

## How it works

1. **You say what you want**, in the chat.
2. **An AI proposes the blocks.** You see them on the schema and move, change or drop what you do not like. Nothing is written until
   you approve it.
3. **Agents write the code and the tests**, each inside one block. Cheap models are enough for most of it.
4. **Karkas checks the result without AI**: the project builds, its tests pass, the code keeps to the schema.

A project you already have works too: Karkas cuts its code into blocks and leaves the files where they are.

## Start

**1. Download** the alpha version [v0.5.0](https://github.com/AbdurahmanTFX/Karkas/releases/tag/v0.5.0):

| Package | Linux x86-64 | Windows x86-64 |
|---|---|---|
| **Karkas**, the application: the window and the command line it runs | [karkas-gui-0.5.0-linux-x86_64.tar.gz](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.5.0/karkas-gui-0.5.0-linux-x86_64.tar.gz) | [karkas-gui-0.5.0-windows-x86_64.zip](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.5.0/karkas-gui-0.5.0-windows-x86_64.zip) |
| **karkas**, the command line alone | [karkas-cli-0.5.0-linux-x86_64.tar.gz](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.5.0/karkas-cli-0.5.0-linux-x86_64.tar.gz) | [karkas-cli-0.5.0-windows-x86_64.zip](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.5.0/karkas-cli-0.5.0-windows-x86_64.zip) |

- **Linux**: unpack and run `./bin/karkas-gui`, or `./install.sh` for a menu entry. It needs glibc 2.38 or newer (Ubuntu 24.04, Fedora 39,
  Debian 13, Arch), libcurl, SQLite 3 and OpenGL 3.3.
- **Windows** 10/11: unpack and run `karkas-gui.exe`, with `karkas.exe` next to it. This port is new: an earlier version ran on a real
  Windows 11, this one was checked under wine only.

**2. Connect an AI**: Project → AI connections. Karkas finds what your computer has: a key (Anthropic, OpenAI, Gemini, DeepSeek,
OpenRouter), a local server (Ollama, LM Studio) or a program on your subscription (Claude Code, Cursor, Codex and others). Keys stay in the
environment, never in a file of the project.

**3. Make a project**: Start page → New project, and tell the chat what the program shall do. For code you already have: New project →
Import project.

The same in a terminal:

```sh
karkas init myproj --idea "a WAV mixer with effects"
cd myproj
karkas ai               # which AI there is, and how to connect one
karkas talk "plan it"   # the chat; karkas gui opens the window
```

## What else is there

- **[Any language](docs/features.md#the-schema)**: C++, Python, JavaScript, Go, Rust, Java and others, 28 in all.
- **[A library of ready blocks](docs/features.md#a-library-of-ready-blocks)** in the internet: sign-in, cache, job queue, search and more, with
  tested code. Sign in with GitHub or Google and drag one onto the schema. Your AI searches it too, and [the site](https://karkas-library.abdurahmanilahunov.workers.dev)
  shows every block.
- **Blocks of your own** can be handed in to that library: a moderator reads each one before others get it.
- **[A model for each kind of work](docs/features.md#the-agents)**: a strong one designs, cheap ones write. You choose the model and its effort
  for the whole project, a level or one block, and see what each has cost.
- **Several projects at once**, as tabs over the schema.
- **[Checks in pull requests](docs/github-action.md)**: what a change did to the schema and where the code left it.
- **[Notes](docs/features.md#the-window)**: a folder of Markdown files as a graph of links.
- **[Your own AI client](docs/features.md#the-agents)** can work with the schema through MCP.

Everything else is in [the full list](docs/features.md). To build Karkas yourself: [docs/building.md](docs/building.md).

## Status

Version 0.5.0 is an **alpha**: it works, but the formats and the window still change between versions. Linux is the main platform, the
Windows port is new. In a C++ project the tests of blocks in another language are not run yet. Parts of the documentation are in Russian,
[the specification](docs/SPEC.txt) too.

## How it was made

Karkas is the author's project: the idea, the specification ([docs/SPEC.txt](docs/SPEC.txt)), the decisions
and the direction are **AbdurahmanTFX**'s. A large part of the code, the tests and the documentation was
written **with AI coding assistants, mainly Claude (Anthropic) through Claude Code**, working stage by stage
under the author's direction; commits made this way carry a `Co-Authored-By: Claude` line. The author set
every stage, checked the results on real projects, found and reported the bugs, and put a great deal of
personal time and effort into it. AI made the amount of code possible; the author made it the program it is.

## License

[GNU AGPL-3.0](LICENSE).
