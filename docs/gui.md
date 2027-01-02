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
it designs come here.

## Several projects

A second project opens as a tab under the menu, and with one project there are no tabs. Builds and programs of the others go on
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
**Design mode** (the pencil) lets you draw the blocks you want as ghosts. Your AI builds the level from the
idea and the sketch, keeps what you drew, and offers better variants as changes. In the mode every tool draws on the
sketch: "+" and Add block add a block of the sketch, a dragged link is a dependency of the sketch (also between real
blocks), Delete removes what is the sketch's, Undo takes back its last change. The schema itself is not edited
there: renaming, ports, merging and removing a real block wait until you leave the mode. A block of the sketch can
have functions and ports, as a real block has: add them in its dialog (`update(dt: float) -> void`, `frames Frame[]`)
or with "Add function or port..." of its menu; a link dragged to one of them names it, and your AI keeps them.

**The selection** (Ctrl+Shift) lights only the chosen blocks and the links between them. It stays when you open
another level or click elsewhere; only Esc clears it.

The left point of a block shows who uses it, the right one what it uses. The shape of a point tells the kind of link:
a circle is data, a diamond an event, an arrow a call, a square a function others call, an open diamond `use`.

## Files

Code, `block.ksl` cards and the place of a problem open as a tab next to the schema. A tab only shows: a card is changed
with the pencil in the inspector, code is written by your AI. The button on the right of the tab opens the file in
your editor at the same line. Karkas finds the editor by itself: `$VISUAL`, `$EDITOR`, then VS Code, Cursor, Zed, Kate,
Notepad++, nvim and others. To choose your own, write it in the project's `karkas.toml`, or for every project in
`~/.config/karkas/config.toml` (Windows: `%APPDATA%\karkas\config.toml`):

```
[gui]
editor_command = "code -g {file}:{line}"
```

## Changes

An AI never edits the schema itself. It proposes a change (`C-0012`), you see it as ghosts on the schema and
as lines `+` and `-`, and approve or reject it, unless changes are approved by themselves (the switch in the panel Task). You can edit the text of a change before that:
`~ @block <id>` chooses a card, `+ line` adds, `- line` removes. Undo brings the previous state back.

## Task

Your AI works in its own chat (Claude Code, Codex, Cursor and others) and Karkas is its tool. The panel Task shows what that AI is at.

- **Your AI**: a click on its name opens it in the folder of the project, in a terminal or in its own window. None yet: a button connects one.
- **Changes now**: the blocks that changed since your last message to it. On the schema they have a yellow dot.
- **Is it done?** Karkas answers by looking: the cards against the code, the build, the tests, whether the program starts and shows
  something in its window. "Check now" asks again. A block the answer names has a red edge on the schema. The AI gets the same answer. When
  it wants to end without having asked, it is sent back, twice at most; then you are told what is missing.
- **Changes of the schema**: approved by themselves while the switch is on, else with "Approve" and "Reject" here.
- **The way back**: the project is kept before each message to your AI. "Go back" first names the files that are lost by it. What is there
  now is kept as well, so this step can be taken back too.

"Give to your AI" and "Copy it for your AI" put a request into the clipboard, for the chat of your AI.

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

The menu Project opens the window of the project: About the project (its name, idea, folder, languages, the rules of project.ksl), Build, run and
tests, and its AI. The menu also opens project.ksl and karkas.toml in a tab. Settings keep what belongs to the program: appearance, schema, keys.

**Build, run and tests** begins with two lists: the language of the project and how it is built. Karkas knows the usual builds of each language (CMake, Meson, xmake, Bazel,
Make and others for C++, Gradle and Maven for Java, npm, pnpm, Yarn, Bun and Deno for JavaScript) and fills in their commands. "Own commands" leaves them to you. A file
the build needs and the project does not have is named. Under the lists stand the commands of karkas.toml (`[project] build_command`, `run_command`, `[test] command`);
a field is saved when it loses the focus or on Enter, an empty one is removed. The folder and the arguments of CMake stand there only where CMake builds.
Another language does not rewrite the code: that is the work of your AI.

**Export to zip**, in the same menu, puts the project into an archive: the files git keeps, or the whole folder with the history and the build
when you tick it. Files that look like keys are named before anything is written. In the tab of a group, or from the menu of a block, only that
block goes out, with the blocks it uses, and the archive opens in Karkas as a project. `karkas export` does the same.

**Send to the Karkas library** lists the blocks that could become ready blocks, and says of the others why not.

## Connecting an AI

Project → AI connections. Connect registers Karkas in Claude Code, Codex, Cursor, Antigravity, OpenCode or another client on your subscription: no key,
no choice of models. Several can be connected at once. Disconnect takes Karkas out of the client again.

**An AI for a block.** The button over the schema, "AI of the block..." in the menu of a block and Project → Who works where give a block and everything inside it
to one of the connected AIs, with its model and how much it thinks. "Open" there starts that AI with the block as its task. The AI you talk to
reads whose block it is, and lets the other one write the code there with `karkas hand <block> "<task>"`. In karkas.toml it is `[blocks]`:
`shop = "claude:sonnet"`.

The [agents of Karkas itself](agents.md), which worked with a key or a local server, are switched off for now.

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
| Conditions | remarks and requests, what an AI sees of the block, what is pinned; in a team, whose block it is |
| Code | the card as text; the pencil edits it |

A yellow number at "Conditions" counts the remarks and requests nobody has answered. The window remembers the tab. Without a selected block the inspector shows the project, in two tabs.

## Pins, guarantees, comments

- **Pin**: an instruction every AI working in the block reads, for example "models only through the MeshForge API".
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
- Your AI writes them (`kk_spec_slice`, `kk_spec_mark`): ask it in its chat for the promises of a block.
- A group and the project show what the outside may rely on and what nobody gives. The program puts this together from the parts, no
  model is asked.
- In a terminal `karkas spec` has the commands for them, for example `karkas spec review`.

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
- **Find with AI**, the round button of the search or Enter: your description goes into the clipboard, for the chat of your AI. It searches the library with
  `kk_shop` and says which blocks fit, why, and what they lack. What the library does not have it can write.
- **An AI searches the library as it is in the internet**: while you are signed in, your AI (`kk_shop`) first brings
  what is new, at most every ten minutes, and says what it looked through. Without the internet or a sign-in it searches the blocks on this computer.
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
