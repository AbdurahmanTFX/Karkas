# 0105. The library in the internet: a signed catalogue, the blocks on one's own computer

Date: 2026-12-25. Status: accepted

## Context

The blocks of the library (ADR 0096, 0103, 0104) come with the program: a new one reaches people with the next release. The user wants them in the internet, and everything that was taken from there to work without it. The place is a free
account of Cloudflare. A server that hands out code other people build into their programs is worth attacking, so what it says must not have to be believed.

## Decision

1. **The library is a folder of plain files behind an address**: `catalogue.json` and `blocks/<author>/<block>/<version>.json`. No program runs on the server, so there is none to break into, and any place that serves files can hold it.
2. **The catalogue is signed, everything else hangs on it.** `catalogue.json` is `{"signature", "catalogue"}`: a text and its Ed25519 signature in one file, so that both are always of the same moment. The text names every version of every block
   with the size and the SHA-256 of its file, the words of their formulas and the versions that were withdrawn. The public key is in the program (`shop::library_keys`, a list: two of them while one replaces the other). The secret one is in no
   repository, on no server and in no service: a file of the person who publishes. Whoever takes over the server can stop it, not change a block.
3. **Every catalogue has a serial number that only grows.** An older one is refused although its signature is good: otherwise a withdrawn block could be offered again.
4. **A version that was published is never changed.** `publish` refuses a second text under the same number, a lower number, a name another author has, and a block that takes one the library does not have. A version can be withdrawn with a reason;
   then it is offered to nobody, also where Karkas itself brought it, and whoever took it is told.
5. **What comes is checked before it is laid**: the signature, the sum, the size (2 MiB a block, 8 MiB the catalogue), the names of the files (no way out of the folder of the block, nothing hidden), and that the card is the block the catalogue speaks
   of. One block that fails holds up no other, and the old version stays. Nothing of it is run: code runs when somebody takes the block and builds the project, as before.
6. **The blocks lie on the computer of the user**, `~/.local/share/karkas/library` (Windows: `%LOCALAPPDATA%`; `KARKAS_LIBRARY` names another place), one folder a block. Every project reads them from there; the internet is needed for the update alone. A
   block from there replaces the one Karkas brought when its version is newer; the folders of a project have the last word.
7. **Karkas goes to the internet when it is asked**: `karkas shop update` or the button in the Library tab. No call at the start, none by an agent. The request says nothing about the project or the person beside what every request says.
   `[shop] library = ""` switches it off; another address is a mirror, the keys stay those of the program, so a project from strangers cannot bring its own blocks this way.
8. **The code of a project is not changed.** After an update one line a block says that there is a newer version or that the one it has was withdrawn.
9. **Monocypher 4.0.2** (BSD-2 or CC0) checks and makes signatures: two C files, audited, no dependencies, the same on Linux and Windows. OpenSSL would be a large library for one function, libcurl does not give its own away, and Schannel has no
   Ed25519. It is always built from the pinned source.
10. **The blocks of the library are under the MIT licence**, said in the catalogue: people put them into programs of every kind, and the AGPL of Karkas itself would keep them from it. Only what is published is meant, not the blocks in this repository.

Publishing: `karkas shop key <file>` makes the key, `karkas shop publish camera_2d --site <folder> --key <file>` puts blocks that pass `karkas shop check` into the folder and signs it anew, `--withdraw camera_2d@1 --why "…"` takes a version back. The
folder is then uploaded as it is.

## Consequences

- Who loses the key cannot continue the library: a new key needs a new version of Karkas. It has to be kept in a second place.
- Who steals it can publish in the name of the library until the next version of Karkas. That is why it is not on the server, and why publishing by other people (stage 6 of the plan) ends with a person who signs.
- A server that always gives the same old catalogue is not noticed by the program; the date of the catalogue is shown.
- Taking a newer version into a project that has the older one is still work by hand: to know whether somebody changed the old code its text is needed. The catalogue names the files of old versions too, so this can be built on it.
- Two authors cannot have a block of the same name yet: the name in a project is the short one. The first one has it.
- One word with two meanings, in the dictionary of Karkas and in that of the library, is reported and the one of Karkas counts.
