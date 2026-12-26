# 0117 — A block travels as one zip, from its author to everybody

Status: accepted, 2026-12-26 (C-0104, C-0105; changes ADR 0105 points about the file, ADR 0107 points 3, 5 and 7, ADR 0113)

## Context

The file of a block was a JSON text only Karkas could make and read. The user decided how the library works: authors hand in a zip and nothing else, moderators download that archive, unpack and read it and say yes, and the shop shows the card of
the block with its description. The owner keeps the last word: a block is signed on their computer.

## Decision

1. **One archive for all steps.** The author hands it in, the moderator downloads it, the owner signs it, Karkas gets it: the same bytes, held together by their SHA-256. Nothing packs it anew on the way. `blocks/<author>/<block>/<version>.zip`,
   the catalogue has format 2.
2. **Any plain zip is taken, not only one of Karkas**, as long as it says one thing only: methods 0 and 8, no password, no zip64, no second name or size of an entry, nothing before, between or after the files, the local header as the list, a right
   CRC. Names stay inside the folder, none is there twice (also not in other letters), no entry is a link or a folder, whatever system it says it is from. At most 200 files, 512 KB packed, 2 MB unpacked, 1 MB a file; the limits are held while
   unpacking, not after it. So what a moderator sees after `unzip` is what everybody gets.
3. **`base.zip` reads as well as writes** (`read_zip`, `zip_text`), with an inflate of its own: about 180 lines, no new dependency. The page and the server have a reader of their own in JavaScript with the same rules.
4. **The page is milder than the server**: it takes the folder around the files and the droppings of an operating system out, says so, and sends a clean archive. It shows the author the card as the shop will show it and what is missing, before
   anything leaves the computer.
5. **A moderator says yes only to what they have downloaded.** The server writes down who took which archive and refuses an approval without it, and an approval of one's own block. The owner may approve their own.
6. **The owner names the moderators on the site** (a table of the server); who is the owner still stands in a variable of the server (ADR 0107 point 3). A moderator who does harm can put a block before the owner, no further.
7. **The owner signs in the window**: Settings, Account, when the key lies beside the settings. The window starts `karkas shop release --look --json`, shows each block with what it asks for, what changed and whether its tests hold
   here, apart from everything else, and signs the ticked ones with `--yes <sha256>`: a yes belongs to one archive. The window never reads the key.
   They are measured here as fully as by the author, about a minute a block: the share the shop shows comes from the author's archive, and nobody else is bound to have looked at it.
8. **The catalogue says more about a block**: its functions, how many guarantees, the share of mistakes its tests notice, the blocks of a kit, the date; and what it is found by: the words of its
   `find` line, its promises in both languages, what its code can stand on. The shop draws the card from it and searches without opening an archive.

## Consequences

- Karkas from before this change does not read catalogue 2 and says that a newer version does. The library has no released version behind it yet, only the program of the user; both change on the same day.
- "What was published is never changed" is set aside once: the blocks are published anew in the new form, with the same versions and texts and new sums. A library that is begun anew goes on with its numbers: `karkas shop publish --after <serial>`.
- Two readers have to agree. They were held against each other on about 96,000 damaged archives: one difference was found (an entry that calls itself a folder without being named as one) and is repaired, with a test.
- The server cannot run the tests of a block. That stays with the moderator (`karkas shop try <file>.zip`) and with the owner before signing.
