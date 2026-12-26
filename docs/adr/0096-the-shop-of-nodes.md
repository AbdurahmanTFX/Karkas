# 0096 — The shop of nodes: ready blocks chosen by what they guarantee

Status: accepted; the blocks are not embedded any more (ADR 0116)

## Context

Every program needs the same things again: a cache, a queue, sessions, a limit of requests. A model writes each of them anew, a
little differently, and forgets the same cases: the entry that is asked for exactly when its time is over, the event whose
listener removes itself, the save that stops in the middle. The formulas of ADR 0095 give a way to ask for such a thing by what it must
guarantee, and their tests give a way to believe the answer.

A prototype of one node (login: 15 guarantees, 30 cases, cores in eight languages, put into 20 programs that existed) showed two things.
In a new project a node saves the work and the mistakes. In a program that has its own login the replacement changes what the program
does, every time: that is a decision of a person and never a step of a tool.

## Decision

1. **A node is a folder of text, and one block** (`templates/shop/<node>/`). `node.ksl` holds a record `@node` (what it is for in Russian, words to
   find it by, its group, its version, what it works with: `take`) and one `@block` with functions, `inv` lines and formula as any block
   has them. Each `give` line is said in words by the `inv` line of the same number. The `proof` lines are the cases a node is checked by, the
   same ones in every language. `cpp/`, `python/` and `javascript/` are laid out as the folder of a block of that language. A **kit** (a web
   service, a game) has no block and only takes others.
2. **Verified means measured.** The tests of a node are named after the guarantee they check (`cache.G1 a value that was put comes back`).
   `karkas shop verify` puts a node into an empty project, runs its tests, changes its code in small wrong ways (ADR 0095) and
   writes for each language what share of the changes was noticed: `checked python code=<hash> all=0.97 G1=0.85`. All of its tests together have
   to notice 80 %. A guarantee is believed when its own tests notice half of the changes in the code it stands on, or some of them when all tests
   together notice 80 %: one function often keeps several promises, and half was too much to ask of a logger whose one method keeps four. What the
   tests of a guarantee let pass and only others notice is named with its line. The hash is of the files that were measured, a node that changed
   since counts as not measured. A node of the program has every case it names in every language it has code for.
3. **Choosing is a computation, no model is asked.** The nodes and what they guarantee are a formal context, "gives" is the comparison of claims
   the search uses. For a set of needs `karkas shop pick` answers with the smallest sets of nodes that give all of them (minimal hitting sets,
   Berge), what comes with them unasked, and for a need no node gives what comes closest. (Lindig used concept lattices to choose from
   a library of components in 1995; there the attributes are words, here they are claims that a program compares.)
4. **What two nodes share is only told.** `karkas shop common` names the families of nodes and what each has in common, said in the most special
   words of the dictionary that fit all of them. That is a hint for whoever divides a project: joining two nodes is a change of the schema,
   and one that easily makes a circle out of two independent blocks.
5. **Taking a node is a change of the schema** (C-NNNN) like any other. A card needs nothing but `origin shop:cache`, a purpose and the links to
   it: the program fills in the functions, the guarantees and the version (`shop.taking`), whoever wrote it, the architect, an agent
   that proposes a change, a person in the file. A function or a guarantee the node does not have is refused with the reason: without the line
   `origin` it is a block of its own. When the change is approved the program lays the code beside the card, brings the words of the formula into
   `words.ksl`, and writes the formula with the hashes of this code and the tests as its proofs. A block that has code of its own is left as it is.
   A language without code gets the card with its cases in the `inv` lines; the agents of the project write the tests and the code from them.
   After that the block belongs to the project, nothing keeps it in step with the shop.
6. **Only where the code begins.** The architect reads the list of nodes, one line each, in projects without imported code; agents have `kk_shop` there. In
   a project with imported code nothing offers a node, a card that names one is refused, and `karkas shop take` asks a person for `--anyway`.
   Joining a node with code that exists is a block of its own between them.
7. **Nobody is paid to write a node again.** In C/C++ no architect writes the `api/` of a laid block, it is frozen as it came. `karkas implement` has no
   tester and no worker for it. When its tests fail in the project it is a block like any other.
8. **Own nodes.** `[shop] folders` of karkas.toml names folders of the same form; `karkas shop pack` makes a node out of a block of the project and
   says what is missing before others can believe it. Nothing is sent anywhere: a catalogue is a folder.
9. **No cryptography of our own.** A node that needs it stands on what the language brings (`hashlib.scrypt`, `crypto.scrypt`) and has no code in a
   language that brings none; its card says so.
10. **Python and JavaScript projects list and run their tests without settings.** `karkas spec tests` and what rests on it needed two commands in
    `[evidence]`. For pytest, unittest and `node --test` they are part of the program now (`templates/evidence/`).

## Consequences

- A new layer of blocks, `shop`, above `build` and below `agents`; a new line of a card, `origin`. A program older than this one calls the line an error, as
  it does the lines of formulas.
- The code of the nodes is written for an empty project: plain types, time and chance handed in from outside, no locks. A card says so, and says how the
  object is made (`made with Cache(limit, ttl?, clock?)`).
- A node is taken once in a project. C++ finds a header and Python a module by its name alone, two copies could not stand beside each other. Whoever
  needs two caches makes two objects.
- A node is not a dependency. What is corrected in the shop later does not reach a project that has taken it; its card says which version it has.
- What binds the blocks together, the program itself, stays the work of the project. A kit is a list, not a skeleton of a program.
- The architect's prompt is about 1,300 tokens longer in a new project.
- The catalogue grows with the binary: about 10 KB a node, compressed less than 3.
