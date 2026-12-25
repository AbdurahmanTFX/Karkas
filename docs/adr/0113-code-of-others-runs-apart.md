# 0113 — Blocks of one's own, handing one in from the window, and the code of others runs apart

Status: accepted, 2026-12-26 (C-0099 and C-0100, what ADR 0107 left open)

## Context

An author had to write a card by hand, name a folder in `karkas.toml` and make a file for the page. A moderator had only their eyes: running the tests of a stranger on the own computer was forbidden, there was nothing to run them apart in. Whoever found
something wrong with a block had nobody to tell.

## Decision

1. **Blocks of one's own lie in one folder of the person**, `~/.local/share/karkas/my_blocks`, and every project reads them. "Add to my blocks" in the menu of a block, or `karkas shop pack <block>`, copies a block there with its guarantees and tests.
2. **The page of such a block leads to the library of all**: what it lacks by the rules, sign in, the name as an author, the word that the code may be given away under MIT, then "Hand it in". A program checks before a person has to read.
3. **The code of others runs apart**: `karkas shop try <file>` lays the block into an empty folder and runs its tests by bubblewrap (`bwrap`), which gives them a room without a network, without the folders of the person and with nothing of the
   environment; they write only into that folder, and memory, files and time have an end. `karkas shop release` does the same before it asks for the signature, and says whether the tests hold. Where there is no bubblewrap (macOS, Windows) nothing is
   run and it is said.
4. **A machine that is thrown away does the same**: the workflow `library-check.yml`, started by hand with the SHA-256 of an approved block, runs it in a container without a network and without a secret. It is a second pair of eyes, no condition.
5. **What the card is silent about is shown to the moderator**: places in the code that look like the network, files, processes or the environment without a line `right`, a right that is new since the last version, a name that looks like that of
   another block. These are hints by words, no proof.
6. **Everybody signed in can complain** about a block, on its page; the moderators read it in their queue, answer by withdrawing the version or by closing it. A block has a page with its promises, rights, description and code.

## Consequences

- bubblewrap uses the kernel of the computer; a hole in the kernel is a hole in the room. For a block one does not trust at all there is point 4.
- The checks need Linux. A moderator on another system reads the code and uses point 4.
