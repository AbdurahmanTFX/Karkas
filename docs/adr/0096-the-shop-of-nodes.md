# 0096 — The shop of nodes: ready blocks chosen by what they guarantee

Status: accepted

## Context

Every program needs the same things again: a cache, a queue, sessions, a limit of requests. A model writes each of them anew, a
little differently, and forgets the same cases: the entry that is asked for exactly when its time is over, the event whose
listener removes itself, the save that stops in the middle. The formulas of ADR 0095 give a way to ask for such a thing by what it must
guarantee, and their tests give a way to believe the answer.

A prototype of one node (login: 15 guarantees, 30 cases, cores in eight languages, put into 20 programs that existed) showed two things.
In a new project a node saves the work and the mistakes. In a program that has its own login the replacement changes what the program
does, every time: that is a decision of a person and never a step of a tool.

## Decision

1. **A node is a folder of text** (`templates/shop/<node>/`): `node.ksl` says what it is for, in English and Russian words to find it by, and holds
   its cards as any block has them, with their formulas. The `proof` lines of these cards are the cases a node is checked by, in every
   language the same ones. `code/<language>/<block>/` holds the code with its tests, laid out as Karkas lays out a block of that language.
2. **Verified means measured.** The tests of a node are named after the guarantee they check (`cache.G1 a value that was put comes back`).
   `karkas shop verify` puts a node into an empty project, runs its tests, looks which functions they run, changes the code a little many
   times (ADR 0095, mutants) and writes for each language what share of the changes the tests of a guarantee noticed. A node of the program
   has all of its cases in each language it names and at least 0.8 for every guarantee.
3. **Choosing is a computation, no model is asked.** The nodes and what they guarantee are a formal context, "gives" is the comparison of claims
   the search uses (`guarantees.entail`). For a set of needs the program answers with the concept they span: the nodes that give all of
   them, the least of these (nothing that gives less would do), what comes with them unasked, and what can still be asked so that something
   is left. Where no node gives everything, the smallest sets of nodes that do. (Lindig used concept lattices to choose from a library of
   components in 1995; there the attributes are words, here they are claims that a program compares.)
4. **What two nodes share is only told.** `karkas shop common` names it. That is a hint for whoever divides a project: joining the two is a change of
   the schema, and one that easily makes a circle out of two independent blocks.
5. **Taking a node is a change of the schema** (C-NNNN) like any other: the cards, with `origin shop:<node>@<version>`. When it is approved the program
   lays the code beside the cards, brings the words of the formulas into `words.ksl`, writes the formulas with the hashes of this code and
   the tests as their proofs. A language without code gets the cards and the cases as `inv` lines; the agents of the project write the
   tests and the code from them. After that the block belongs to the project, nothing keeps it in step with the shop.
6. **Only where the code begins.** In a project with imported code nothing is taken by itself: `karkas shop take` refuses unless a person says
   `--anyway`, agents cannot say it. An import never proposes a node. Joining a node with code that exists is a block of its own between them.
7. **Own nodes.** `[shop] folders` of karkas.toml names folders of the same form; `karkas shop pack` makes a node out of a block of the project whose
   guarantees are all proved. Nothing is sent anywhere: a catalogue is a folder.
8. **No cryptography of our own.** A node that needs it stands on what the language brings (`hashlib.scrypt`, `crypto.scrypt`) and has no code in a
   language that brings none; its cards say which library belongs there.
9. **Python and JavaScript projects list and run their tests without settings.** `karkas spec tests` and what rests on it needed two commands in
   `[evidence]`. For pytest, unittest and `node --test` they are part of the program now (`templates/evidence/`).

## Consequences

- A new group of blocks, `shop`, above `build` and below `agents`; a new line of a card, `origin`. A program older than this one calls the line an error, as
  it does the lines of formulas.
- The code of the nodes is written for an empty project: plain types, time and chance handed in from outside, no locks. A card says so.
- The C++ of a node is compiled and tested with Karkas's own tests, its Python and JavaScript where the interpreter is there.
- A node is not a dependency. What is corrected in the shop later does not reach a project that has taken it; `karkas shop` shows which version it has.
- Kits (a web service, a game) are nodes that only take others. What binds the blocks together, the program itself, stays the work of the project.
- The catalogue grows with the binary: about 10 KB a node, compressed less than 3.
