# ADR 0073 — files open in Karkas, and the editor outside is a text editor

Status: accepted, 2026-12-16

## Context

A double click on a code file in the inspector opened a browser, "Open card in editor" opened a word processor.
Karkas started `editor_command`, whose default was `xdg-open {file}`: the program the desktop has for that type of
file. Most desktops have none for `text/x-c`, and `xdg-open` then gives the file to the browser; a `.ksl` is
`text/plain` and goes wherever plain text goes. On Windows `ShellExecute` does nothing for `.ksl` and starts
Visual Studio for `.cpp`. An editor of the terminal (nvim) is started without a terminal and is not seen at all.

## Decision

- Everything that opens a file opens a tab of Karkas: the files of a block, the card (inspector, tree, schema menu),
  the place of a problem (at its line). Cards are colored as in the inspector (`ksl_lang.hpp`).
- Code and cards stay read only in the tab: a card is changed in the inspector, with the preview of the change
  (ADR 0033), code by the agents or in the user's editor.
- One button of the tab, "Open in the external editor", starts a text editor at the line of the cursor.
- Which one (`core::editor_command`): `editor_command` of karkas.toml or of the user's config.toml, then `$VISUAL`,
  `$EDITOR`, then the first known editor found: windows first (VS Code, Cursor, Zed, Sublime, Kate, gedit, ...), then
  editors of the terminal inside a terminal (`kitty nvim +{line} {file}`). On Windows the usual folders of installed
  editors come first and Notepad is last. Nothing found: a message that names the setting.
- The desktop's choice is never used for files of a project. `xdg-open {file}` in an existing karkas.toml means "not
  chosen", and new projects have the line only as a comment.

## Consequences

- A double click on a file does what one click does.
- Links, pictures and folders still open with the desktop's program: there it knows the type.
- Tests: `editor_test.cpp` (the order, terminals, Windows folders, the old default).
