# 0101 — A level is shown at once, the project is read beside it

Status: accepted, 2026-12-25 (amends ADR 0095)

## Context

Moving from one level of blocks to another took a noticeable time, said the user. Measured on the source of Karkas itself (129 blocks, a debug build): 7.0 seconds from the double click to the new level,
2 to 3 seconds in a release build. Four causes, one behind the other:

- One thread did everything between a click and the picture: it brought the index up to date, opened the book of the promises (ADR 0095) and laid the level out, and only then was there something to show. The layout
  and all the other parts of a level need 10 milliseconds. The book needed 6,900 and was opened anew at every change of the selection.
- After a change of any file the index comes before the level. That takes seconds, and up to thirty when another program is writing the index.
- A new level was drawn for two frames where the old one had been, and jumped into its place after them.
- The thread of the window read all tickets and all cards from the disk at every new level, for the list of the tickets below: a frame of 80 to 100 milliseconds.

## Decision

1. **The project is read in a thread of its own** (`Reader`). It owns the index and the book. What it has read is a `Reading`: a snapshot, the schema, the runs, the changes, the order of the tickets; it stays as it
   is while the next one goes on. What did not change is shared between two readings, not read again. The panels take these from the model instead of the disk, and what they read themselves (pins, remarks) they read
   once for each reading, not for each level.
2. **Another level, another block, an opened group is answered from what is known**, at once. The thread that answers never waits for the reader. What takes longer than a moment comes into the picture when it is there:
   the promises of the parts, and the text "what the agents see", which is made only while somebody looks at it.
3. **When a project is opened, the window shows what was known when it was open last**, and goes on reading beside it. A project of notes waits for its texts.
4. **What somebody changed in the window is shown together with the project as it is after it.** The message "saved", an undo, a proposed change belong to the first reading that has seen the change: nobody sees
   the message beside the old picture. `Model::settled` says that nothing has changed since that was not read yet; what a panel concludes from a block being gone (the selection leaves it) waits for that.
5. **A level is put into its place before its first frame**, from the positions and sizes the model gives its blocks, and once more after they were drawn, for the names a block needs more room for than was thought.
6. **Two parts of the reading itself are quicker.** The links between the units of the code (`analysis.units`) are looked up in one table of names, where each name was looked for in every linked block; the type of a
   signature is brought into the form of a card in one pass, without regular expressions (`analysis.facts`). The results are the same: the graph of Karkas' own source line for line, 132,048 types one by one.

## Rejected

- Only to make the book quicker: two seconds instead of seven are still a delay at every click, and the next larger project has it back.
- To keep the book and read it again after a change only. The first click after each change would wait as before, and while agents work something changes all the time.
- To answer in the thread of the window itself: a level of a hundred blocks takes longer to lay out than a frame.
- To show an empty level with "is being read": what was known a second ago is nearly always right, and it is what one looks for.

## Consequences

- On the same project and the same debug build a level is there 24 milliseconds after the double click, one or two frames; the model of a level takes 3 to 20 instead of 6,900 to 7,000.
- For a moment the window can show a block that is gone from the disk already. It is corrected by the next reading, a fraction of a second later, seconds later after a change of much code.
- The promises of a block come later than the block, seconds later when the project was just opened or its code changed. The inspector says that they are being read.
- One thread more, and while a project is read anew the readings before and after it are both in the memory.
