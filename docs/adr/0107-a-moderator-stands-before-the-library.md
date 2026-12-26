# 0107 — A moderator stands before the library of all

Status: accepted, 2026-12-25 (changes the plan behind ADR 0104: nothing unchecked is offered; continues ADR 0105)

## Context

The library in the internet (ADR 0105) took blocks from the owner of its key alone. The plan was to show the blocks of other people at once, with the mark "unchecked". The user decided otherwise: every block passes a moderator, people sign in
with GitHub or Google, and the account says who is a moderator.

## Decision

1. **Nobody gets a block before it was approved and signed.** What waits is seen by its author and by a moderator, in no search and in no catalogue. There is no mark "unchecked": there are no such blocks.
2. **The server is a small program beside the files** (the same Worker, with a database). It signs people in, takes a block as one file, keeps the queue and the decisions. It asks GitHub for no rights at all and Google for `openid`; it keeps the
   number of the account, the login name of GitHub and the chosen name as an author, no e-mail and no token.
3. **Who is a moderator stands in a variable of the server**, a list of accounts such as `github:<number>`. It is read at every request, it is in no database a fault of the program could write to, and a name that changes hands gives no right.
4. **The key stays on the moderator's computer.** To approve on the page is not to publish: `karkas shop release --key <file>` brings what was approved, checks each block by the rules of the library, shows its card, its rights and its files (new,
   changed, gone) and asks. After a yes it signs the new catalogue and hands it in. The only right to hand one in is the signature, the command signs in nowhere. Whoever takes over the server can stop the library, not change a block of it.
5. **What is signed is the text that was approved**, byte for byte: the decision names the SHA-256 of what was read, the program makes the file anew from its parts and refuses another one. A block that fails is left out with the reason, the others go.
6. **What was published is not changed**, by the server either: a catalogue that is older, that lacks a version or has another sum for it is refused.
7. `karkas shop bundle <block>` makes the file for the page and says before what a moderator would have to send back: what `karkas shop check` finds, and words the library does not have.

## Consequences

- The tests of a block of somebody else are run by nobody yet. The numbers of its card (`checked`) are the word of its author. A moderator reads the code and does not run it on the own computer without isolation; the page names the lines with
  the network, files, programs and the like, found by words, which is a hint and no proof. Runs in isolation are the next stage (5 of the plan).
- A block that was approved lies readable at the address until it is signed; it is in no catalogue, and Karkas takes nothing that is not signed.
- The first author of a name of a block has it: two authors cannot have a block of the same name (ADR 0105), also while one of them waits.
- From the first release of this kind on, the folder of the site is not the newest state any more; the blocks of the owner go the same way (`karkas shop release <blocks>`). `publish` stays for a library of one's own without a server.
- The program of the server and its tests are not in this repository.
