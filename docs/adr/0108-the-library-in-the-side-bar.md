# 0108 — The list of the library stands in the side bar, a block has the whole middle and is dragged onto the schema

Status: accepted, 2026-12-25 (changes point 8 of ADR 0103)

## Context

The library was one tab in the place of the schema: the list on the left, the page of a block on the right. Beside the explorer that made three columns of lists before the first word about a block, and the page got the narrow rest. The user asked
for the list in the place of the explorer and the whole middle for the block. With the list beside the schema the two fields "into which group" and "who calls it" were the long way round: the user asked to drag the block to where it
belongs. After an update the list began with the names of all 32 blocks that had come; "updated" is what one wants to know.

## Decision

1. **The list is a view of the side bar**, like the explorer, the search and the changes: the search, the filters, the blocks. Its icon shows it, a second click hides the side bar. The schema stays in the middle until a block is chosen.
2. **The page is a tab beside the schema and has the whole middle.** A row of the list opens it, or a question to the AI, whose answer stands on the page of the block one needs. The tab stays while the side bar shows something else.
3. **The update is a small icon in the upper right corner** of the list, beside the cross; where the panel has no header of its own (docked with others, floating) it stands beside the search. What came of it is one word, "Updated". What a person
   has to know is still said in full: what could not be brought and why, a newer or a withdrawn version of a block the project has.
4. **A block is dragged from the list onto the schema**, and the place says what the fields said: on a closed group it comes into that group, on a block it stands beside it and that block calls it, on the empty place it comes into the group
   around it, or the level that is shown. While it is dragged the schema comes to the front, outlines what is under the mouse and says it in words. A locked schema takes nothing. The fields are gone from the page; its button takes the block to
   the level that is shown, called by nobody.
5. **What is let go is a change like any other** and waits for its approval, only that is asked for beside the new block, where the eyes are. The block stays where it was let go, and the others stay where they are.
6. **A block is drawn as a block** on its page: its functions on the left edge, its guarantees below them, the same picture as that of the block somebody describes. A click on a guarantee makes it a line of that description. The number of its cases
   and its claim are said when the mouse is there.
7. **Its languages are a list that opens**, with those the project has. A block without code in any of them shows all of its own, to look at. The filter of the list still shows a block in any language.
8. **The filters Topic, Language and Base are searched**: each opens with a field for a part of the name, in either alphabet and either case, and Enter takes the first match. With a library that grows, reading such a list costs more than typing.
9. **A person keeps blocks for later** on a shelf of their own, "Saved", beside the whole list: a button on the page of a block puts it there, the row and the page take it away again. The shelf is kept in the settings of the window, not in a
   project. A block that has left the library stays on it as a name with a way to remove it. (Added 2026-12-26 at the wish of the user.)

## Consequences

- Between ADR 0096 and 0103 the shop was a view of the side bar too, with each block folded into its width. That is not back: the page never stands in the side bar.
- Looking at a change that waits for its approval takes the place of the list, as both are views of the side bar; the page stays.
