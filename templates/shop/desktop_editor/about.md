# desktop_editor

## What it is for

The things every editor of documents needs and nobody wants to write again, in one step.

## How it works

It takes six blocks, and your program ties them together:

- `undo` holds the states of the document; a change is a new state.
- `save_file` writes the document and its copy, so that a crash costs nothing.
- `settings` holds what the user chose; its text is saved by `save_file` too.
- `messages` says every text in the language of the user.
- `search_index` finds documents by their words.
- `event_bus` tells the title bar, the list of files and the index that a document was saved.

## Modes

None: it works in one way.

## Settings

None.

## Example

The user types: `undo.push(new text)`. Ctrl+S: `save_file.save(path, text)`, then `event_bus.emit("saved", path)`; the index and the window listen.

The folder `example` of each language has the whole of it: a note is written, a change is taken back, the note is saved, and a new start of the
program finds its text, its language and its words.

## What it does not do

- It draws no window.
- It does not know the format of your documents.
- It has no code of its own: each block of it can be taken alone as well.
