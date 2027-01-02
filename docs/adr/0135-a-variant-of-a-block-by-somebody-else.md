# 0135: Somebody else than its author may add a variant to a block of the library

Date: 2027-01-03. Status: accepted. Extends ADR 0103 (variants), ADR 0107 (a moderator stands before the library) and ADR 0117 (a block travels as a zip). New block `shop.variants`
(C-0156).

## Why

A block has one author, and a name belongs to the first who took it. Whoever needed the same block on another base or in another language had to publish a block of another name: the same functions and
guarantees twice, found apart from each other. The user asked that a block that is there can be continued: "the same logic on another base or in another language".

## Decision

1. **What is added is a variant** (ADR 0103): a folder `<language>` or `<language>.<base>` and its lines in the card. The functions, the guarantees and the tests are those of the block, so whoever takes
   it gets the same promise. A new line `variant <variant> by <name>` says who wrote it. Karkas reads it from 0.5.1 on; an older one says that a newer version reads the block.
2. **It is the next version of the block, not a block of its own**: one archive as before, signed and measured as a whole. The name stays `<author of the block>/<block>`.
3. **Nothing else may change, and a program says so**, not the eye of the moderator: every other file is the same byte for byte, every other line of the card the same in the same order. Of the card they
   may write the version, `variant`, `checked`, `install`, `link` of their variant, `base` of a base only they stand on, and a `right` of a kind the block did not ask for. The check runs on the server, on
   the page before anything is sent, in `karkas shop send` and before the signature (`added` of `shop.variants`, `addition` of the site).
4. **A name is not lent.** A new `variant … by` names the person who sends the block. A variant is repaired by its writer or by the author of the block, by nobody else. A new version of the author that
   leaves out a variant of somebody else is refused.
5. **The author of the block is not asked.** A moderator is, and the owner who signs. Asking would leave blocks without a variant because somebody does not answer; what the author promised is held by the
   tests, which are the author's.
6. **One at a time**: while something of somebody else waits for a block, nobody else sends one for it. The next one begins with the version that has it.

## Consequences

- A block grows with its variants and has one limit of 512 KB (ADR 0117). Whoever takes it gets one variant laid into the project, but the whole archive comes to the computer.
- A right counts for the whole block: one on Redis makes the card ask for the network. The line says for which variant.
- `karkas shop verify` runs tests one by one in C++, Python and JavaScript. A variant in another language could not be measured, so `karkas shop variant` refuses it. Go, Rust and the others are a stage of
  their own: how such a block lies in a project, how its tests are listed and which lines they run.
