# 0103 — The library: ready blocks in variants, found by a description, in a tab of their own

Status: accepted, 2026-12-25 (amends ADR 0096; point 8 is changed by ADR 0108)

## Context

A node of the shop had one code per language: plain, in memory, for an empty project. That is right for many programs and wrong for some: a cache that is empty after every restart, a job queue that forgets its jobs, a
limit of requests that two processes count each for themselves. Whoever needed more had to write the block again.

One met the shop as a narrow list in the side bar: a search by words, and each block folded into the width of a hand. There was no way to say exactly what one needs, and nobody who understands what is meant when the words
are other ones.

The user asked for a library: in the place of the schema, like the view of the extensions in VS Code, with a search, with filters, with an AI that looks through it, where one describes the block one wants, roughly or
exactly, and chooses in a block that fits how it is made: "in another language, or on the base of some library".

## Decision

1. **A node has variants.** A variant is a language, and what the code stands on when that is not only the language itself: the folder `python` holds its own code, `python.sqlite` the code that stands on SQLite. In
   `node.ksl` the line `base sqlite SQLite: …` says what that gives, `base_ru` the same in Russian, `install python.argon2 argon2-cffi` what has to be installed first.
2. **The same tests hold for every variant.** The tests of the language are run against it too. It brings tests of its own only for what its base adds (`test_cache_sqlite_the_entries_are_there_after_a_restart`), and only files it lays in the
   place of the language's own are different. So a variant cannot promise less than the card says, and whoever changes their mind takes the other one and finds the same functions and guarantees.
3. **Each variant is measured** (`karkas shop verify`, ADR 0096): `checked python.sqlite code=<hash> all=0.89 G1=0.55 …`.
4. **A base is there for what own code cannot give**, not to have more to choose from:
   - SQLite for `cache`, `job_queue`, `sessions`, `idempotency`, `search_index`, `rate_limiter`: what was kept survives a restart, and several processes work on one file. It comes with Python and with Node from 22.13.
   - Argon2id for `passwords`: OWASP names it first and scrypt, on which the own code stands, where it is not available. Python needs `argon2-cffi`, Node has it from 24.7.
5. **The card keeps the choice**: `origin shop:cache@1 lang=python base=sqlite`, with a note on what the base gives and needs. `karkas shop take login --base sqlite --base argon2` takes for every block that comes the first base it has
   such code for, and its own code where it has none, and says which ones those are. A base nothing of the choice stands on is an error that names those there are. `karkas shop pack` keeps the base of a block.
   In a project of several languages what works together comes in one of them: the first all of it has code in, one with code on the wanted base before others. `login` in C++ cannot call `passwords` in Python.
   Who asks for `login` in C++ all the same gets a card of `passwords` that says `lang=cpp` and has no code yet: the agents write it, and nothing in Python is laid in its place.
6. **A block is described, not only named** (`shop.wanted`, no model): roughly, in a few words, or exactly, by its functions and by what it guarantees. Every line gets its answer: a block has it, has something like it,
   or has not. A function fits by its name, by another word for the same (`enqueue`, `add`, «добавить») and by the number of its arguments; a guarantee by the words it says, in English or Russian, or by the comparison of
   claims of ADR 0096 where it is a claim (`keeps(session)`) or that of a block (`cache.G3`). What only the code on a base gives answers a line too, with its base: "survives a restart" is `job_queue` on SQLite. A few
   words do the same: "a persistent cache" and «кэш на диске» are `cache` on SQLite, and its page opens there. What asks for a base is a short table (kept over a restart, known to several processes, a database, what
   OWASP wants) and the names of the bases; what is only like such a word ("restore", "a queue to process pictures") asks for none. Topic, language and base are a condition, words are a weight. What comes along with a
   block answers for it (`login` brings `passwords`), but such a line counts half, and of a kit that is every line: whoever describes a block wants one, not ten. Where no block gives all the guarantees, the smallest
   choices do.
7. **A model reads the library when somebody asks it to** (`karkas shop ask`, "Find with AI"; role `librarian`, tier cheap). It gets the description and what each block is for, does and guarantees, no code, and names at most
   five blocks, why they fit and what they lack. The program takes only blocks and bases there are and asks again for the rest. "None of them" is an answer too and says what a new block would have to do.
8. **The library is a tab of the editor, in the place of the schema**, and no view of the side bar any more: on the left the search, the filters and the list, on the right one page. The first row of the list is the block one
   needs, drawn like a block of the schema whose lines are typed; who has a line stands at its end. The page of a ready block has the variants on top, then the way into the project, then what it does, guarantees and its code.
9. **What the library does not have goes to the chat**, as a text in its box. Nobody sends anything in the name of the user.
10. **Another variant comes in the place of the one the project has**, as a change like any other (`karkas shop take cache --base sqlite`, "Replace with this variant" on its page): the card names the other one, and with the
    approval come its code, its tests and its formula, while the files only the first one had go. Only code that stands there as the library gave it is replaced, every file is compared; code somebody has changed belongs to
    the project (ADR 0096), and the refusal names the file. A file of the project's own that stands where one of the new code belongs is not written over either. Before, a block that was removed and taken again kept the code of its first variant under a card that named the other one, and nobody was told.
11. **Beside C++ a block of another language is whole as well.** It has no `api/`: nobody is sent to write one, `karkas approve api` and `karkas implement` do not wait for it, and D08 asks it for its own tests. Such a project
    came to a stop at the first ready block in Python ("api/ is not frozen for: cache").

## Rejected

- To ask the model with every letter that is typed: it costs money and seconds, and most lines are answered without it.
- An index of embeddings, for a search by meaning without a question to a model: one more thing to install and to keep, for some thirty blocks. Words, other words for the same and claims find what there is; who needs more asks.
- A button "Take" in every row of the list, as VS Code has "Install": what one takes is a variant, at a place of the schema. The page asks for both.
- A node of its own for each (`cache_sqlite`): the list would grow by what is the same thing to whoever looks for it, and nothing would hold the guarantees together.
- Redis as a base: it needs a server. Tests that pass only where one runs prove nothing elsewhere, and what it gives here SQLite gives without one.
- To replace code somebody has changed, or to merge the changes into another variant: that is work for whoever changed it, or for an agent with a task.
- C++ on SQLite for now: the C++ nodes are templates over the key and the value, a table needs a way to write them down. That is another interface, not another variant.

## Consequences

- Variants on SQLite write keys and values as JSON: what is not JSON needs the own code.
- They take a path as their last parameter, `:memory:` without one, and the wall clock, because a time has to mean the same after a restart.
- The tests of the variants run with those of the nodes (`ctest -L nodes`), where the interpreter and the module are there.
- A pin of a level (`[levels]`) does not count for the librarian: it looks up a block of no level. `[roles] librarian` chooses its model.
- The question grows with the library, by about 150 tokens a block; the model reads the sixty that have most to do with the description.
- "Shop" stays the word of the code, of the command line and of the line `origin shop:`: cards and projects hold it. `karkas library` is another name of `karkas shop`.
