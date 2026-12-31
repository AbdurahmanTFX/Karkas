# The Karkas window

Everything the window does not explain by itself. The Russian text is in [gui.ru.md](gui.ru.md). Both are built
into the program: Start page → Reference, or Settings → Reference.

## Start

| Button | What opens |
|---|---|
| New project | an empty folder becomes a project; you tell your AI what to build |
| New project → Import project | the code of a folder becomes one box on the schema, the libraries of others closed ones; the files stay where they are |
| Open folder | a project opens at once; any other folder becomes a project |
| New notes | a folder of Markdown notes linked by `[[name]]` |

An empty project opens with the panel Task (see below): connect your AI there and tell it in its own chat what to build. The blocks
it designs come here. Where the agents of Karkas work instead, it opens with their chat: talk the program over, and when you say
that it shall be built, the architect answers with blocks, you approve them, and only then is anything written.

## Several projects

A second project opens as a tab under the menu, and with one project there are no tabs. Agents, builds and programs of the others go on
working, a yellow dot marks them. The plus opens another project, the cross or the middle button of the mouse closes one, and Karkas asks first
when something works there. Ctrl+PageDown and Ctrl+PageUp go through the tabs, Ctrl+Shift+W closes one. The next start opens the same tabs.

- **A group as a project**: right click → "Open as a project". The tab shows that group alone, its changes go into the same project.
- **A ready block as a project**: "Look inside" on its page in the library. That tab is only for looking, "Take into the project" stands on top.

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
**Design mode** (the pencil) lets you draw the blocks you want as ghosts. The architect builds the level from the
idea and the sketch, keeps what you drew, and offers better variants as changes. In the mode every tool draws on the
sketch: "+" and Add block add a block of the sketch, a dragged link is a dependency of the sketch (also between real
blocks), Delete removes what is the sketch's, Undo takes back its last change. The schema itself is not edited
there: renaming, ports, merging and removing a real block wait until you leave the mode. A block of the sketch can
have functions and ports, as a real block has: add them in its dialog (`update(dt: float) -> void`, `frames Frame[]`)
or with "Add function or port..." of its menu; a link dragged to one of them names it, and the architect keeps them.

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

## Task

In a new project your AI works in its own chat (Claude Code, Codex, Cursor and others) and Karkas is its tool. In the place of the chat
stands the panel Task: what that AI is at.

- **Your AI**: which one works here, or a button that connects it.
- **Changes now**: the blocks that changed since your last message to it. On the schema they have a yellow dot.
- **Is it done?** Karkas answers by looking: the cards against the code, the build, the tests, whether the program starts and shows
  something in its window. "Check now" asks again. A block the answer names has a red edge on the schema. The AI gets the same answer. When
  it wants to end without having asked, it is sent back, twice at most; then you are told what is missing.
- **Changes of the schema**: approved by themselves while the switch is on, else with "Approve" and "Reject" here.
- **The way back**: the project is kept before each message to your AI. "Go back" first names the files that are lost by it. What is there
  now is kept as well, so this step can be taken back too.

"Give to your AI" and "Copy it for your AI" put a request into the clipboard, for the chat of your AI.

Project → MCP → "Who does the work" changes between your AI and the agents of Karkas. The sections Chat and Tickets are about these agents.
A project made before keeps them until you change it.

## Chat

The chat is a talk with the AI you connected, and this AI can use Karkas. Write as to a colleague; it sees by itself
whether you talk or want something done.

| You write | What happens |
|---|---|
| "hello", "how is the sound mixed?" | an answer; it looks into the schema and the code when it has to. Nothing is changed, built or tested |
| "what if every user had a profile?" | you talk it over: it knows the project and what was said before, and starts nothing yet |
| "good, do it", "add a reverb", "the volume is not saved" | it gives the agents a ticket with all you agreed on, waits for them and tells what came of it |

What it does before its answer stands in one line over it, a click opens the steps. Under the answer stand the tickets
it made and the changes that wait for you, with Approve and Reject. It approves nothing without your words: say it in
the chat or press the button, then it goes on with what the change was for. With "Approve changes by itself" in the menu
of the chat nothing waits. A link in an answer opens the file in a tab, a web address in the browser.

While an answer is being written or agents work, you can write on: the message waits its turn, the cross under it
takes it back. A sketch you approve meanwhile waits in the same way: until its turn comes it is a draft, and what you
still draw goes along. If you close the window before that, the next window shows the message as "Not sent": the arrow
under it sends it, the cross puts it back into the box. The square stops what runs. "Clear the conversation" begins a
new one: the AI knows what stands in the chat, of a long one its last part.

You can select and copy text of an answer, tables too: between the cells of a row stands a tab, so a table goes into a
spreadsheet as it is.

Every message is one request to the AI, a greeting too. Which model answers: Project → Who works where, the first row of
"By role" (`[roles] assistant`). By default it is the model chosen for the whole project, otherwise the medium one. An MCP
client is started anew for every message, so it takes longer to answer than a model by key or on your own server.

Under the text stands what the message is about: the whole project, a block, the selected blocks or a ticket. Agents
may change only that. When something outside has to change, they leave it and say what and where.

A text that begins with `/` goes past the assistant: the command starts at once. The list opens with the first `/`.

| For | What happens |
|---|---|
| `/worker <text>` | the worker writes code |
| `/tester <text>` | the tester writes or corrects tests, never the code |
| `/architect <text>` | the architect changes cards and api, writes no code |

The orchestrator gets such a request first and picks the block; there the named agent takes it.

| Command | What it does |
|---|---|
| `/task <text>`, `/debug <text>` | a ticket for a piece of work, or for a bug, without a talk |
| `/design <idea>` | the architect makes the first level |
| `/expand <block>` | develops a block into smaller ones |
| `/ticket run <id>` | gives a ticket to the agents |
| `/approve <id>`, `/change reject <id>` | decides a change |
| `/ask <block> <question>` | a question to the agent of a block, changes nothing |
| `/check`, `/test` | compares the schema with the code, runs the tests |

Enter sends, Shift+Enter starts a new line.

When the work of a ticket is done, the designer looks at the program in screenshots (a page in a headless browser, any
other program by `[design] screenshot_command`) and sends back what is wrong with the picture, at most twice. The
screenshots stay in `.karkas/design/`. The menu by the input → Agents switches the tester and the designer off and on
(`[agents] tester`, `designer` in karkas.toml). One switched off shows as a chip by the input; a click switches it on.
Without the tester no new tests are written, the existing ones still run, and nobody but its author tries the repair of a
bug.

Before the ticket of a bug closes, another agent (the tester) tries to break the repair. What it breaks goes back to the
block in the same ticket, at most three times; after that the ticket is yours, as "fixed in part". Builds and tests run as
long as they need: only what has printed nothing for ten minutes is ended (`[limits] silence_s`), and Stop ends them too.
A run that was ended counts as "not finished": the ticket stays open.

## Tickets and agents

A ticket is one piece of work: facts, status, what was done. Agents read it as it is written at their next run, so you
may correct it by hand. A ticket an agent works on cannot be saved: stop the agent first.

Tickets that share no block can run at the same time. Stop ends an agent after its current step and leaves
the ticket open.

A ticket that stopped on something only you resolve is not run again while nothing changed: its cards, api/,
approvals and the AI the agents run on. When you connected another AI since, the ticket says so and has "Continue
with the new AI". When nothing changed and you want another try anyway, the refusal in the chat has "Run anyway".

Clearing a list changes only the view. Tickets, journals and test results stay on disk, Restore shows them again.

## Run

The green triangle builds and runs, the Run menu can also run without building. Karkas runs the program of the entry block.
A project made with `lang auto` takes the language of its code at its first build (C++ is then built by the CMake
Karkas generates). When a project's own build makes exactly one program, that program is written to `karkas.toml`
as `run_command` and runs. Otherwise name the command in `karkas.toml`:

```
[project]
build_command = "npm install"
run_command = "npm start"
```

Commands are run by `sh` from the folder of the project.

## Terminal

The tab Terminal of the bottom panel is your shell in the folder of the project, as in a terminal of the desktop:
colors, vim, htop, less, the mouse for programs that ask for it. It starts when the tab is first opened; Ctrl+`
opens it from anywhere. While it has the keyboard, the keys are the shell's (Ctrl+C, Ctrl+R, F-keys); only chords
with Ctrl+Shift stay Karkas's.

| Keys | What they do |
|---|---|
| Ctrl+Shift+C, Ctrl+Shift+V, Shift+Insert | copy the selection, paste |
| Shift+PgUp, Shift+PgDn, the wheel | the last 5000 lines |
| Drag, double click | select text, a word; with Shift also in programs that take the mouse |
| Right click | copy, paste, select all, clear, start the shell again |

When the shell ends, Enter starts it again.

## The project

The menu Project opens the window of the project: About the project (its name, idea, folder, languages, the rules
of project.ksl and how its agents work), Build, run and tests, and its AI. Build, run and tests holds the commands of
karkas.toml (`[project] build_command`, `run_command`, `[test] command`; where CMake builds also the build folder and
CMake arguments): a field is saved when it loses the focus or on Enter, an empty one is removed, and its quiet line says
what Karkas does without it. A project in Python, JavaScript, Rust or Go has "Fill in the usual commands". Imported C and
C++ code without a CMakeLists.txt, with a Makefile for instance, needs its commands named here. The menu also opens
project.ksl and karkas.toml in a tab. Settings keep what belongs to the program: appearance, schema, keys.

**Export to zip**, in the same menu, puts the project into an archive: the files git keeps, or the whole folder with the history and the build
when you tick it. Files that look like keys are named before anything is written. In the tab of a group, or from the menu of a block, only that
block goes out, with the blocks it uses, and the archive opens in Karkas as a project. `karkas export` does the same.

**Send to the Karkas library** lists the blocks that could become ready blocks, and says of the others why not.

## Connecting an AI

Project → AI connections. Where your AI does the work (see Task), it only has to be connected: no key, no choice of models. The rest of
this section is about the agents of Karkas. One AI is enough for them; several can share the work.

- **API**: Anthropic or anything compatible with OpenAI. Karkas keeps the *name* of the environment variable with
  the key, never the key. `export DEEPSEEK_API_KEY=...` before starting Karkas.
- **Local server**: Ollama or LM Studio, found when it runs.
- **MCP client**: Antigravity, Claude Code, Cursor, Codex and others on your subscription. Connect registers Karkas in
  the client; the client then takes the turns of the agents. Headless clients connected to the project start by
  themselves when the switch in Project → MCP is on; when it is off, let the client answer the waiting agents once via
  the button over the chat or the message `serve the karkas agents`, also while the task runs. A connected AI of
  "On this computer" has Disconnect in place of its state: a client loses Karkas and its AI leaves the project; a key
  or a local server takes its AIs (`[models.*]` of that provider) out of the project. The roles, levels and blocks
  that used them go back to their defaults.

Project → Who works where: a block beats its level, a level beats the role. The rest takes the default of its role.

**Model**: every list shows the models you can use, each once, by its name: Haiku 5.5, Sonnet 5.5, Opus 5.5. With several connections (a key, Claude Code,
Antigravity) each has its own group. The quiet words at the right say what the project has a model for; "auto, by size of the task" picks between those three by itself.

**Thinks**: how long the model thinks before it answers. More of it makes a hard task come out better, but takes longer and costs more. "as usual" leaves it to the
model. For the task at hand both stand in the menu of the chat; a chip beside the message says so until you click it away. A client that has no such setting is not
offered one.

## Panels

Drag a panel by its title to any edge or onto another panel. The menu Windows shows and hides them. A panel lies
over the others only when you choose that in the menu of its title; otherwise it goes back to its place.

"Separate window" in that menu makes the panel a window of the desktop. Its first row has the button "Back into the
main window" (in a narrow window its icon alone), and a right click on the row lists the places. Closing that window
with the window manager also brings the panel back, nothing is lost. On Wayland its menus and tooltips stay inside it,
also on a tiling compositor (Hyprland, sway).

Sizes: drag a border, or the point where two borders meet to move both. A window is pulled by its sides and corners.
Dialogs open in the middle of the window, never larger than it, and can be resized; a preview of a change has Back,
which opens its form again as you filled it.

Themes: Settings → Appearance. Seven palettes, the first grey one among them, each dark or light (the moon
and the sun); a click changes the window at once.

## The inspector

On the right stands the selected block. Its name, state, purpose and buttons stay on top, the rest is in four tabs:

| Tab | What is in it |
|---|---|
| Files | the card and the code, folder by folder; a click opens a file. A group lists the blocks inside |
| Block | what it guarantees, in words and as formal promises; its ports; the tickets that changed it |
| Conditions | remarks and requests, what the agents see of the block, what is pinned; in a team, whose block it is |
| Code | the card as text; the pencil edits it |

A yellow number at "Conditions" counts the remarks and requests nobody has answered. The window remembers the tab. Without a selected block the inspector shows the project, in two tabs.

## Pins, guarantees, comments

- **Pin**: an instruction every agent working in the block reads, for example "models only through the MeshForge API".
- **Guarantee** (`inv`): what the block always keeps true; its contract tests check it.
- **Comment**: between people, the AI never sees it. Turn it into a pin or a ticket when it should act.

## Formal promises

In the inspector, tab "Block", the guarantees have two pages: "In words" and "Formal promises". A block is divided into small parts, and each part says what it guarantees, in claims
like `decodes(zstd_block) @multithread`. The program compares these claims: by them a ticket finds its place without reading code, and
after a change only the part that changed has to be read again.

- Under each guarantee stands what is behind it: a person who confirmed it, a document, its tests and how many small wrong changes they
  notice, or only a model that read the code. The functions it speaks of open their place in the code.
- **Orange**: the code changed since, nobody looked at it. The tick on the right means "I looked at it and it holds"; the tick of a part
  confirms all of it.
- "Write the promises" (later "Bring up to date") lets a model write them for this block or group. "Only the price" says first how many tokens and how
  much money that is. `[spec] budget_usd` in karkas.toml stops it at a sum of yours.
- A group and the project show what the outside may rely on and what nobody gives. The program puts this together from the parts, no
  model is asked.
- In the chat `/spec` runs the commands for them, for example `/spec find "the counter jumps after a pause"` or `/spec review`.

## The library

The button "Library" on the left (Ctrl+Shift+X) shows the list in the side bar, in the place of the explorer: blocks that are built again and again, such as sign-in, sessions, a cache, a
queue of jobs, settings, search or undo. Each comes with its card and guarantees, with code and tests in C++, Python and JavaScript, and with a
measure: how many small wrong changes of its code its tests notice. The button once more hides the list. A click on a block opens its page in the middle, as a
tab beside the schema. The small arrows in the upper right corner of the list bring new blocks from the internet.

- **Saved**: the bookmark on a block puts it on the shelf "Saved", the same one in every project; a second click takes it away.
- **Sign in**: the library opens after that, and the first look brings the blocks, as none is built into the program. Then they need no internet. The page opens in the browser and shows the same code as the window. Settings →
  Account signs you out, here or everywhere, lets you choose the name before your blocks, and deletes the account.

- **Search**: say in a few words what the block must do. The list follows every letter, without AI. "Topic", "Language" and "Base" keep only what fits. Each of them opens with a field to look a name up.
  What needs a base opens on it: "a cache that survives a restart" or "on the disk" is the cache on SQLite.
- **The block you need**, the first row of the list, is described exactly: line by line, its functions and guarantees, as on a card. At the end of each
  line stands the block that has it (✓) or something like it (≈), with its base when only the code there does: "job_queue on SQLite" survives a
  restart. When only several blocks together give all the guarantees, the page names the smallest choices.
- **Find with AI**, the round button of the search or Enter: a model reads what each block does and names those that fit, why, and what they lack. It
  sees no code. The role is `librarian`, a cheap model does. What the library does not have the chat can write: the description goes
  into its box, and you send it.
- **An AI searches the library as it is in the internet**: while you are signed in, the chat, "Find with AI", the architect and an AI client of your own (kk_shop) first bring
  what is new, at most every ten minutes, and say what they looked through. Without the internet or a sign-in they search the blocks on this computer.
- **Drag a block from the list onto the schema**, to the place where it belongs: on a group it comes into that group, on a block that block calls it, on the empty
  place it comes to the level you see. The place is outlined while you drag. Then "Approve" stands beside the new block.
- **The page of a block** draws it as a block, with its functions and guarantees, and shows its code. On top you choose the **variant**: the language, of those
  your project has, and what the code stands on. "Own code" needs nothing; on SQLite what the block keeps survives a restart and is shared by several processes; passwords
  also come on Argon2id. The same tests hold for every variant.
- A guarantee you click there becomes a line of the block you need.
- "Take into the project" puts the block into the group on the screen. It is a change of the schema like any other: a ghost on the
  canvas, and after your yes the card, the code and the tests are there. No model is asked.
- A block the project has opens in the variant it has there. Choose another one and "Replace with this variant" brings that code in its place, as
  a change you approve. Only code nobody has changed since it was taken is replaced: the rest belongs to your project.
- If the project has imported code, the page says it first: a ready block in the place of code that works changes what the program
  does, and that is your decision.
- **A newer version**: the page says when the library has one, "Renew in the project" proposes it as a change. Code you changed stays as it is.
  Blocks that came along with another one and that nobody needs any more are named, "Take them out" removes them.
- Kits (a web service, a desktop editor, a game, a worker) take several blocks at once.
- **Blocks of your own**: right click on a block → "Add to my blocks". Every project on this computer can take it then. Its page says what it lacks for
  the library of all, and "Hand it in to the moderator" sends it. `[shop] folders` in karkas.toml names further folders of blocks.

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
