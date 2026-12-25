# ADR 0115: a project or a block of it goes out as a zip

Status: accepted (2026-12-26)

## Context

A block can be opened as a project of its own (ADR 0111). The user asked for the next step in the menu "Project": put the project into a zip, and do the same with such a block, to keep it, to send it, or to hand it to the library.

## Decision

1. **"Export to zip" in the menu "Project"**, and in the menu of every block. In the tab of a block it means that block. A dialog says how many files there are, how large they are and where the archive goes: beside the folder of the project, under a name nobody has.
   `karkas export [FILE] [--block ID] [--all]` is the same without the window.
2. **What git keeps goes out**: the files it knows and the new ones it does not ignore. The build and the history can take gigabytes, and what `.gitignore` leaves out is often a key. "The whole folder" is one tick away. Without git, folders of a build, `node_modules` and the like stay out, and of
   `.karkas` what its own `.gitignore` names.
3. **Files that look like keys or passwords are named before the archive is written**: `.env`, `*.pem`, `id_rsa` and others. They are not taken out: only the person knows.
4. **A block brings the blocks it uses**, however far, and the cards of the groups they lie in. All paths stay as they are, so the includes hold and Karkas opens the folder as a project. The dialog names the blocks that come along.
   A card of a program's start goes along where the block has none, else the check would miss it.
   `karkas.toml` stays at home: its commands are about the whole program.
5. **"Send to the Karkas library"** lists the blocks of the project, or of the opened block, that the library could take, and says of the others why not. The button puts one among one's own blocks (ADR 0113) and opens its page, from where it goes to the moderator. The zip is not what the library
   takes: it wants a card, tests and a measurement, and it signs text, not archives.
6. **The archive is written here** (`base.zip`): deflate with the fixed codes, zip64, links as links. curl is built without zlib on purpose, and a dependency for one function that only writes would have to be packed for three systems.

## Consequences

- An archive is a tenth to a fifth larger than one of `zip`.
- A group cannot go to the library as one: a node is one block without links. That needs nodes that hold several blocks, a change of the format on the server too.
