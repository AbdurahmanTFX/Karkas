<p align="center">
  <img src="docs/media/logo.png" width="140" alt="Karkas icon">
</p>

<h1 align="center">Karkas</h1>

<p align="center">
  <b>An IDE where a project is a tree of blocks: your AI writes the code, Karkas shows what it is made of and whether it works.</b>
</p>

<p align="center">
  <a href="https://github.com/AbdurahmanTFX/Karkas/releases/latest"><img src="https://img.shields.io/github/v/release/AbdurahmanTFX/Karkas?label=beta" alt="Beta version"></a>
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

1. **You tell your AI what you want**, in its own chat: Claude Code, Codex, Cursor or another one. Karkas is its tool.
2. **It designs the blocks.** They appear on the schema, and you see what the program is made of before there is code.
3. **It writes the code and the tests**, reading the card of a block instead of the whole project.
4. **Karkas says whether it is done, not the AI**: it builds the project, runs the tests, starts the program and looks whether its window shows
   something. A stub in place of code is named, and the AI goes on.
5. **One step takes it back.** The project is kept before each message, without git.

A project you already have works too: its code is [one box on the schema](docs/features.md#a-project-you-already-have), and only what a
task needs is cut out of it.

## Start

**1. Download** the beta version [v0.5.2](https://github.com/AbdurahmanTFX/Karkas/releases/tag/v0.5.2):

| Package | Linux x86-64 | Windows x86-64 |
|---|---|---|
| **Karkas**, the application: the window and the command line it runs | [karkas-gui-0.5.2-linux-x86_64.tar.gz](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.5.2/karkas-gui-0.5.2-linux-x86_64.tar.gz) | [karkas-gui-0.5.2-windows-x86_64.zip](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.5.2/karkas-gui-0.5.2-windows-x86_64.zip) |
| **karkas**, the command line alone | [karkas-cli-0.5.2-linux-x86_64.tar.gz](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.5.2/karkas-cli-0.5.2-linux-x86_64.tar.gz) | [karkas-cli-0.5.2-windows-x86_64.zip](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.5.2/karkas-cli-0.5.2-windows-x86_64.zip) |

- **Linux**: unpack and run `./bin/karkas-gui`, or `./install.sh` for a menu entry. It needs glibc 2.38 or newer (Ubuntu 24.04, Fedora 39,
  Debian 13, Arch), libcurl, SQLite 3 and OpenGL 3.3.
- **Windows** 10/11: unpack and run `karkas-gui.exe`, with `karkas.exe` next to it. This port is new: the tests of this version
  passed on a real Windows Server 2025, nobody has used its window on Windows by hand yet.

**2. Make a project**: Start page → New project. For code you already have: New project → Import project.

**3. Connect your AI** with the button Karkas shows, open it in the folder of the project and say what the program shall do. No key is needed.

The same in a terminal:

```sh
karkas init myproj --idea "a WAV mixer with effects"
cd myproj
karkas ai connect claude   # or cursor, codex, ...; then tell it in its own chat what you want
karkas done                # is it done? what is missing?
karkas undo                # the project as it was before the last message
```

## What else is there

- **[Any language](docs/features.md#the-schema)**: C++, Python, JavaScript, Go, Rust, Java and others, 28 in all. In a C++ project the tests of a block in
  another language run with the others.
- **[A library of ready blocks](docs/features.md#a-library-of-ready-blocks)** in the internet: sign-in, cache, job queue, search and more, with
  tested code. Sign in with GitHub or Google and drag one onto the schema. Your AI searches it too, and [the site](https://karkas-library.abdurahmanilahunov.workers.dev)
  shows every block.
- **Blocks of your own** can be handed in to that library: a moderator reads each one before others get it. A block that is there can be
  [continued](docs/library.md#a-variant-of-somebody-elses-block): the same in another language or on another base.
- **[An AI for each block](docs/features.md#your-ai-and-karkas-as-its-tool)**: give a block to one of the AIs you connected, with the model you choose for it.
- **[Any build](docs/gui.md#the-project)**: CMake, Meson, Cargo, Gradle, npm and others from a list, or commands of your own.
- **Several projects at once**, as tabs over the schema.
- **[Checks in pull requests](docs/github-action.md)**: what a change did to the schema and where the code left it.
- **[Notes](docs/features.md#the-window)**: a folder of Markdown files as a graph of links.

Everything else is in [the full list](docs/features.md). To build Karkas yourself: [docs/building.md](docs/building.md).

## Status

Version 0.5.2 is a **beta**: it works, but the formats and the window still change between versions. Linux is the main platform, the
Windows port is new. Parts of the documentation are in Russian, [the specification](docs/SPEC.txt) too.

## How it was made

Karkas is the author's project: the idea, the specification ([docs/SPEC.txt](docs/SPEC.txt)), the decisions
and the direction are **AbdurahmanTFX**'s. A large part of the code, the tests and the documentation was
written **with AI coding assistants, mainly Claude (Anthropic) through Claude Code**, working stage by stage
under the author's direction; commits made this way carry a `Co-Authored-By: Claude` line. The author set
every stage, checked the results on real projects, found and reported the bugs, and put a great deal of
personal time and effort into it. AI made the amount of code possible; the author made it the program it is.

## License

[GNU AGPL-3.0](LICENSE).
