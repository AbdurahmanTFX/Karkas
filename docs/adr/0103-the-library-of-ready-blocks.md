# 0103 — The library: ready blocks in several variants

Status: accepted, 2026-12-25 (amends ADR 0096)

## Context

A node of the shop had one code per language: plain, in memory, for an empty project. That is right for many programs and wrong for some: a cache that is empty after every restart, a job queue that forgets its jobs, a
limit of requests that two processes count each for themselves. Whoever needed more had to write the block again. The user asked for it: "when I open a block I can choose how it is made: in another language, or on the
base of some library".

## Decision

1. **A node has variants.** A variant is a language, and what the code stands on when that is not only the language itself: the folder `python` holds its own code, `python.sqlite` the code that stands on SQLite. In
   `node.ksl` the line `base sqlite SQLite: …` says what that gives, `base_ru` the same in Russian, `install python.argon2 argon2-cffi` what has to be installed first.
2. **The same tests hold for every variant.** The tests of the language are run against it too. It brings tests of its own only for what its base adds (`test_cache_sqlite_the_entries_are_there_after_a_restart`), and only files it lays in the
   place of the language's own are different. So a variant cannot promise less than the card says, and whoever changes his mind takes the other one and finds the same functions and guarantees.
3. **Each variant is measured** (`karkas shop verify`, ADR 0096): `checked python.sqlite code=<hash> all=0.89 G1=0.55 …`.
4. **A base is there for what own code cannot give**, not to have more to choose from:
   - SQLite for `cache`, `job_queue`, `sessions`, `idempotency`, `search_index`, `rate_limiter`: what was kept survives a restart, and several processes work on one file. It comes with Python and with Node from 22.13.
   - Argon2id for `passwords`: OWASP names it first and scrypt, on which the own code stands, where it is not available. Python needs `argon2-cffi`, Node has it from 24.7.
5. **The card keeps the choice**: `origin shop:cache@1 lang=python base=sqlite`, with a note on what the base gives and needs. `karkas shop take login --base sqlite --base argon2` takes for every block that comes the first base it has
   such code for, and its own code where it has none, and says which ones those are. A base nothing of the choice stands on is an error that names those there are. `karkas shop pack` keeps the base of a block.

## Rejected

- A node of its own for each (`cache_sqlite`): the list would grow by what is the same thing to whoever looks for it, and nothing would hold the guarantees together.
- Redis as a base: it needs a server. Tests that pass only where one runs prove nothing elsewhere, and what it gives here SQLite gives without one.
- Changing the variant of a block that was taken: its code belongs to the project by then (ADR 0096). Take the other one beside it, compare, remove the first.
- C++ on SQLite for now: the C++ nodes are templates over the key and the value, a table needs a way to write them down. That is another interface, not another variant.

## Consequences

- Variants on SQLite write keys and values as JSON: what is not JSON needs the own code.
- They take a path as their last parameter, `:memory:` without one, and the wall clock, because a time has to mean the same after a restart.
- The tests of the variants run with those of the nodes (`ctest -L nodes`), where the interpreter and the module are there.
