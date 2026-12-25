# 0106 — The ready blocks take any type, describe themselves and pass the rules of the library

Status: accepted, 2026-12-25 (carries out point 7 of ADR 0104)

## Context

By the rules of ADR 0104 the blocks of before lacked an author, a description, limits and examples. Twelve of them asked in C++ to change their code first: `using Value = std::string;  // put the type of your project here`. A block a
person has to rewrite is neither general nor the one that was measured.

## Decision

1. **In C++ these twelve are templates**: `Cache<Key, Value>`, `EventBus<Event>`, `Idempotency<Answer>`, `JobQueue<Job>`, `Migrations<Data>`, `ObjectPool<Object>`, `Outbox<Body>`, `pager::page(items, key, after, size)`, `Router<Route>`,
   `SearchIndex<Id>`, `Sessions<User>`, `History<State>` of `undo`. A comment at the class says what is asked of the type.
2. **Each has a source file all the same.** What does not depend on the type stays there: the paths of `router`, the words of `search_index`, the random token of `sessions`, the clocks. Where nothing is left the file includes the header and
   nothing else. Karkas took a block without a file in `impl/` for one that is still to be written: as a header alone, `cache` got a skeleton and a worker that would have cost money (found by the tests of the design). The check of a node asks
   for the file, so no block of another author runs into this. Repaired the same day (T-0025): a header that has a body for all it declares is written code; the file stays asked for, released versions of Karkas need it.
3. **Where nothing comes back it is an empty `optional`**, not an empty text: `Result::answer` of `idempotency`. A type without an empty value fits too. `Outbox` calls the text of a message `body`, `page` takes the key as a function or a field
   (`&Note::number`), as its Python and JavaScript forms do.
4. **Their version is 2.** Whoever took version 1 keeps it: the code belongs to the project. Python and JavaScript are the same as before and carry the same number.
5. **The tests use types of their own beside texts**, one without an empty value and a function among them, inside the cases there were.
6. **Every block has** an author, `about.md` and `about.ru.md`, what it leaves to others, and an example in each language that says something when it runs. Blocks with code on SQLite ask for the right `files`, also where the plain code is taken
   (the coarseness ADR 0104 speaks of): the reason in the card says that it is for SQLite.
7. **A kit has a description and no code.** The rules asked a kit for `about.md` and the check of a node forbade it every file; `about.md` and `about.ru.md` are allowed now.

## Consequences

- An error in the type of a user is told by the compiler inside the header of the block. The comment at the class is what helps then.
- A block with a virtual base or a C interface is still possible; nobody needed one.
- `karkas shop check` finds nothing lacking in all 32, so all of them can go into the library in the internet.
