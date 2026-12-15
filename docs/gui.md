# The Karkas window

Everything the window does not explain by itself. The Russian text is in [gui.ru.md](gui.ru.md). Both are built
into the program: Start page → Reference, or Settings → Reference.

## Start

| Button | What opens |
|---|---|
| New project | an empty folder becomes a project; the first message of its chat is your idea |
| New project → Import project | Karkas reads the code of a folder and proposes blocks over it; the files stay where they are |
| Open folder | a project opens at once; any other folder becomes a project |
| New notes | a folder of Markdown notes linked by `[[name]]` |

An empty project opens with the chat. Describe the program in your own words: the architect answers with blocks,
you approve them, and only then is anything written.

## Schema

| Action | What it does |
|---|---|
| Wheel, right button drag | zoom, move around |
| Click a block | its card opens in the inspector |
| Double click a group | go inside |
| Shift+double click a group | open it in place |
| Shift+click a block | keep its links lit, several blocks can be lit; Esc clears |
| Ctrl+Shift+click a block | select the block itself: any number, of any level, in the tree too |
| Drag a block, drag its corner | move it, resize it |
| Drag from the right point of a block to another block | add a link: drop it on a function to call that function |
| Drag a line | bend it; a double click on the bend removes it |
| Right click a line, or Delete | remove its links |

**Arrange** lays the level out in ranks with few crossings; the arrow beside it takes that back.
**Lock** leaves only looking: nothing is moved, linked or changed.
**Sketch** lets you draw the blocks you want as ghosts. The architect builds the level from the idea and the
sketch, keeps what you drew, and offers better variants as changes.

**The selection** (Ctrl+Shift) lights only the chosen blocks and the links between them. It stays when you open
another level or click elsewhere; only Esc clears it. While it is there, messages of the chat stay inside these blocks.

The left point of a block shows who uses it, the right one what it uses. The shape of a point tells the kind of link:
a circle is data, a diamond an event, an arrow a call, a square a function others call, an open diamond `use`.

## Files

Code, `block.ksl` cards and the place of a problem open as a tab next to the schema. A tab only shows: a card is changed
with the pencil in the inspector, code is written by the agents. The button on the right of the tab opens the file in
your editor at the same line. Karkas finds the editor by itself: `$VISUAL`, `$EDITOR`, then VS Code, Cursor, Zed, Kate,
Notepad++, nvim and others. To choose your own, write it in the project's `karkas.toml`, or for every project in
`~/.config/karkas/config.toml` (Windows: `%APPDATA%\karkas\config.toml`):

```
[gui]
editor_command = "code -g {file}:{line}"
```

## Changes

Agents never edit the schema themselves. They propose a change (`C-0012`), you see it as ghosts on the schema and
as lines `+` and `-`, and approve or reject it. You can edit the text of a change before that:
`~ @block <id>` chooses a card, `+ line` adds, `- line` removes. Undo brings the previous state back.

## Chat

Write in plain words. Under the text stands what the message is about: the whole project, a block, the selected
blocks or a ticket. Agents may change only that. When something outside has to change, they leave it and say what
and where.

| For | What happens |
|---|---|
| `/worker <text>` | the worker writes code |
| `/tester <text>` | the tester writes or corrects tests, never the code |
| `/architect <text>` | the architect changes cards and api, writes no code |

The orchestrator gets the request first and picks the block; there the named agent takes it. The list opens when
the text starts with `/`.

| Command | What it does |
|---|---|
| `/design <idea>` | the architect makes the first level |
| `/expand <block>` | develops a block into smaller ones |
| `/task <text>`, `/debug <text>` | a ticket for a piece of work, or for a bug |
| `/ticket run <id>` | gives a ticket to the agents |
| `/approve <id>`, `/change reject <id>` | decides a change |
| `/ask <block> <question>` | a question to the agent of a block, changes nothing |
| `/check`, `/test` | compares the schema with the code, runs the tests |

Enter sends, Shift+Enter starts a new line.

## Tickets and agents

A ticket is one piece of work: facts, status, what was done. Agents read it as it is written at their next run, so you
may correct it by hand. A ticket an agent works on cannot be saved: stop the agent first.

Tickets that share no block can run at the same time. Stop ends an agent after its current step and leaves
the ticket open.

Clearing a list changes only the view. Tickets, journals and test results stay on disk, Restore shows them again.

## Run

The green triangle builds and runs, the Run menu can also run without building. Karkas runs the program of the entry block.
For a project with its own build, name the command in `karkas.toml`:

```
[project]
build_command = "npm install"
run_command = "npm start"
```

Commands are run by `sh` from the folder of the project.

## Connecting an AI

Settings → Connections. One is enough; several can share the work.

- **API**: Anthropic or anything compatible with OpenAI. Karkas keeps the *name* of the environment variable with
  the key, never the key. `export DEEPSEEK_API_KEY=...` before starting Karkas.
- **Local server**: Ollama or LM Studio, found when it runs.
- **MCP client**: Claude Code, Cursor, Codex and others on your subscription. Connect registers Karkas in the client;
  the client then takes the turns of the agents. Claude Code starts by itself when it is installed (Settings → MCP);
  with "No" there, let it answer the waiting agents once: the button "Claude Code" over the chat, or the message
  `serve the karkas agents`, also while the task runs.
- **Karkas AI**: does the schema work on the Karkas Hub. Optional.

Settings → Who works where: a block beats its level, a level beats the role. The rest takes the default of its role.

## Panels

Drag a panel by its title to any edge or onto another panel. The menu Windows shows and hides them. A panel lies
over the others only when you choose that in the menu of its title; otherwise it goes back to its place.

Sizes: drag a border, or the point where two borders meet to move both. A window is pulled by its sides and corners.

Themes: Settings → Appearance. Seven palettes, the first grey one among them, each dark or light (the moon
and the sun); a click changes the window at once.

## Pins, guarantees, comments

- **Pin**: an instruction every agent working in the block reads, for example "models only through the MeshForge API".
- **Guarantee** (`inv`): what the block always keeps true; its contract tests check it.
- **Comment**: between people, the AI never sees it. Turn it into a pin or a ticket when it should act.

## Notes

`[[title]]` links a note to another one. Drop images on a note or paste them with Ctrl+V. A note saves itself after a
pause. Removing a note takes it off the schema, its file stays.

## Keys

Settings → Keys shows the keys of every command and tool. Click the keys and press the new ones; Esc leaves them as
they were, the cross takes them away. Keys another command had move to this one, and the row says whose they were. A
letter without Ctrl or Alt works while no text is being written.

These stay as they are:

| Keys | What they do |
|---|---|
| Shift+click, Ctrl+Shift+click | keep a block's links lit, select a block |
| Esc | clear the selection, close a window |
| Ctrl+C, Ctrl+A, Ctrl+V | copy, select all, paste |
