# 0095 — Formulas: what each part of a block guarantees, and the search by them

Status: accepted, 2026-12-22 (extends SPEC 3.8, 4.4 to 4.6; the plan of the user: "search of blocks by guarantees", its appendices A, B, C)

## Context

An agent that gets a task has to find the place first, and it does that by reading. On zstd the index of Karkas 0.3.2 saved nothing there: tokens B/A 1.00 and 1.09. In the
user's experiment a model wrote formal guarantees for 20 blocks, another one translated each task into a formula, and a program without a model compared the two: the right block was
found for 7 of 10 real commits, for about 390 tokens a task.

Two costs stand against it. Writing the guarantees took 34,000 tokens a block. And they rot: a change inside a block of a thousand lines means reading the whole block again to say
whether its guarantees still describe it. Measured here (chars / 4, median of a commit): the leaf 49,000 tokens, the functions that were touched 8,000.

What others offer for the same trouble was read before the measurement was planned: [competitors.md](../specsearch/competitors.md). Nobody was found who does the whole; the pieces are
named there with their authors.

The user's answer to the second cost: divide a block into small narrow ones with a formula each. A change is compared with the formula of its small block, and the general block puts
its formula together from theirs, without a model.

## Decision

1. **A leaf is divided into parts.** A part is a name and the functions that belong to it, 60 to 400 lines about one thing. It is a line of the leaf's card, not a folder: no file moves,
   no library is added, nobody has to approve it. The program divides (by calls, shared data and files), functions that call each other in a circle stay together, and the division is
   kept when the code changes.
2. **A part has a formula**: what it guarantees (`give`) and what it relies on from others (`need`), in a small language that a program can compare. A model writes it, or a human.
3. **Everything above a part is computed.** The formula of a leaf or a group is assembled from its parts: the guarantees something outside uses, and the needs nothing inside meets. No
   card holds it, so it cannot disagree with the parts. If the formula of a part did not change, nothing above it does.
4. **The one who changes a part says whether its formula still holds.** The hash of the code stands beside the formula, so the program knows which formulas are behind the code.
   The agent that made the change has the code in its context already: "it still holds", or the lines that changed, cost it a few hundred tokens instead of a new reading. Who relies on
   a guarantee that is gone is looked at next, and nobody else.
5. **Search compares formulas, without a model.** A task is a formula too (`need`, `given`, `context`, `preserve`). The answer names parts, not blocks, with the level of each match.
6. **Models are asked in five places only**: to write the formula of a part (and, when switched on, to criticise it), to turn the text of a task into a formula, to read the code of the
   suspects of a bug, and to say which test checks which guarantee. Each run goes through the same loop, journal and cost table as the other agents.
7. **A guarantee is trusted by its evidence**: `code` (a model read the code), `requirement` (it comes from a document or an `inv` line), `test` (its tests kill half of the mutants of
   that code, or some of them while all tests of the block kill four of five), `human` (somebody confirmed it).
8. **All of it is optional.** A project without `words.ksl` and without parts works as before, and its agents get the same context, byte for byte.

## The language

### Lines of a card (`leaf`, `entry`, `shared`)

```
area    defines=format implements=decompressor
part    sequences code=91ab03cefe12aa01 zstd_decompress_block.c
give    sequences.G1 decodes(sequences_section) ev=ZSTD_decodeSequence,ZSTD_execSequence at=4f2a91c03b77e1d0
give    sequences.G2 keeps(repeat_offsets) @multi_block src=test ev=ZSTD_decodeSequence at=77d0c1aa52be9f13 kill=0.80
need    sequences.A1 builds(fse_table)
proof   sequences.G2 "decoder: repeat offsets survive a block"
```

- `part <name> [code=<hash>] <function or file>...`: a file stands for everything in it that no other part names. A long list goes on in a second line of the same name. `code` is the
  hash of those functions of the part that are evidence of no guarantee, as they were when the formula was written; without it the part has no formula yet. So a change is told apart: under
  the evidence of a guarantee only that guarantee is asked again, elsewhere the part is read again.
- `give <part>.G<n> <claim> [@condition...]` with `kind=impl` (how it works inside, not what callers rely on), `src=`, `ev=` (functions of the part, or a document), `at=` (hash of that
  evidence), `rely=` (which needs and guarantees it rests on; without it: every need of the part), `doubt=` (the author thinks the code is wrong here), `kill=`.
- `need <part>.A<n> <claim> [by=<block>:<part>.G<n>|by=<part>.G<n>|by=<block>|by=outside]`: the supplier is found by the program among the parts this one really calls; `by=` names it
  where no call shows it.
- `proof <part>.G<n> "<test>"`: a test that checks this guarantee.
- `area defines=... implements=...`: the block is the source of truth for the area, or only follows it.

An identifier belongs to its part (`sequences.G2`), so two people who work on two parts never make the same one. From outside: `lib.decompress.block:sequences.G2`.

A part names functions, not line numbers: line numbers change with every commit above them. A name defined twice in a leaf is written with its file, `impact.cpp:names_of`. Where a
function belongs, the closest first: the part that names it; the part that names its class, when the class is written in the same file; the part that names its file; the part that
names a class written elsewhere; the part that names nothing (it takes what is left); the part it is tied to most, with equal ties the first on the card. A file that is divided is
listed by none of its parts, so a new function goes where its calls go; a part that holds four fifths of a file or more lists the file, and the others what they took out of it.

The hash of a function is that of its text without comments and spaces. It stays the same when the function moves inside its block, and a forward declaration in a source file does not
count. When a part is divided further, the piece its guarantees speak of keeps the name.

The ordinary views do not show these lines, they count them (`formula 3 parts, 14 guarantees`): a card that grew by them would cost every reader.

### The dictionary: `words.ksl`

```
@words  zstd
type    zstd_frame is=data "a zstd frame (RFC 8878)"
type    frame_header of=zstd_frame "magic, window, content size, dictionary, flags"
cond    multi_block not=single_block "the data spans several blocks"
pred    displays(in, inv) is=reports "shows X to the user in the place Y"
area    format "the zstd format"
rule    C1 on=add,change parses(cli_option, command_line) => displays(cli_option, long_help) documents(cli_option, man_page)
```

`is`: a kind of. `of`: a part of. `not`: conditions that cannot hold together. A model may propose types and conditions; predicates, areas and rules are written by people. Seventeen
predicates come with Karkas (`templates/spec/predicates.ksl`): parses, displays, documents, stores, sets, accepts, encodes, decodes, verifies, computes, keeps, reports, reads, writes,
builds, measures, and communicates, the parent of those that tell somebody something.

### When a claim answers a requirement

Each argument of a predicate has a role: `in` (the block handles any X: a more general X is a stronger claim), `out` (its result is an X: a more special X is stronger), `inv` (only the
same word). Levels and weights: `exact` 1.0; `plugin` 0.9 (stronger than asked); `part` 0.6 (about a part of what was asked); `weaker` 0.4; `related` 0.3 (a predicate with a common
parent). The first two are the exact and the plug-in match of Zaremski and Wing (1997) for components found by their specifications; a closed dictionary stands in place of their logic,
so no prover is needed and every comparison ends. A condition of the claim that the task does not name lowers the match (0.7 when it covers a part of the situation, 0.5 when it is about another one) instead of
dropping it; one that contradicts the task (`not=`) drops the claim. Rules of the project add requirements that weigh half and never count as covered.

The rows of the answer are parts, with the range of places they share, the smallest sets of parts that cover every requirement, and the suppliers of what those parts need. A row is
trusted as much as the weakest of the claims it was found by. What excludes a word excludes its kinds too, on both sides of a `not=`.
`legacy` is the profile of the user's first experiment, kept for comparison; `v1.1` is the one in use.

### Assembling

- Visible outside a block: guarantees that are not `kind=impl`, of parts whose code something outside the block uses (or that belong to the entry).
- A need is met by a part that this one calls or uses and that gives it at `exact` or `plugin`. A supplier that only exists somewhere in the project does not count: joining all possible
  suppliers with "or" hides a broken link (checked on 6,000 random sets).
- Putting formulas together is sound only where the assumptions do not go in a circle (the same check: sound in all 5,657 sets without a circle, wrong in all 343 with one). Circles are
  named; such a place needs a test of the whole or a human.
- A property that belongs to nobody alone (compress, then decompress: the same bytes) is a guarantee of the function that joins the pieces when there is one, else of a test.

## What the program checks

New codes, beside E, W and D: `G01` unknown predicate, `G02` number of arguments, `G03` unknown word, `G04` a condition where a type belongs or the reverse, `G05` an identifier twice,
`G06` a claim of a part the card lacks or a function in two parts, `G07` a `rely` that cannot be read, `G08` a circle in the dictionary, `G09` an unknown parent, `G10` a wrong kind of
parent, `G11` an unknown area (errors); `G20` a guarantee without evidence, `G21` a part without a guarantee for its callers, `G22` more than 25 guarantees in a part, `G30` a formula behind
its code, `G23` a reference to a guarantee that is not on the card any more, `G31` evidence that is not in the code or belongs to another part, `G32` a part that cuts a circle of calls,
`G33` a circle of assumptions, `G34` a need whose named supplier says something else now (warnings).

`G01` to `G23` need only the cards and are said by the checks of the schema. `G30` to `G34` need the code: `guarantees.change` wraps the analyzer of `analysis.drift`, and the programs use
that one, so `karkas check`, `kk_check`, the window and the agents see them beside the drift.

## Where it lives

| block | what it does |
|---|---|
| `project.model`, `project.words` | the lines of a card, the dictionary and its checks |
| `analysis.facts`, `analysis.units` | the functions of a file with their ends and hashes; who calls and uses whom |
| `guarantees` (new layer, above `analysis`) | `entail` one claim against another, `search`, `parts` the division, `assembly`, `change` what is behind and who is affected, `slice` the code of a part with the formulas of its neighbours, `fog` parts without a formula that may hold a request and those that are not worth one, `book` all of it asked as text; the group `worth`: `history` what a commit makes one read again, `measure` how well the search finds known places |
| `edit.marks` | writes parts, formulas and words into the cards; reads and writes them as JSON cards of the plan (`karkas.spec.card/1.1`) |
| `build.evidence` | `rig` the tests one at a time in a copy of the project, `coverage` which test runs which function and the suspects of failing tests, `mutants`, `shrink` the smallest failing change, `review` a change told by its guarantees |
| `agents.engine.formulas` | the runs of the models: `asking` one question, one answer, one bill; `marking`, `finding`, `proving` (tests linked with guarantees, tests written from them) |
| `agents.bench` | `methods` the older bench; `trial` the measurement that is announced before it runs |
| `apps.cli`, `apps.mcp`, `apps.gui` | `karkas spec ...`, `karkas trial ...`, `kk_spec_search`, `kk_spec_card`, `kk_spec_slice`, `kk_spec_mark`, the inspector |

## How it is used

| command | what it does | a model |
|---|---|---|
| `karkas spec divide --all` | divides the blocks into parts and writes them on the cards | no |
| `karkas spec mark [what] [--dry-run]` | writes the formulas of the parts that have none or are behind; `--dry-run` says the tokens and the price | marker, critic |
| `karkas spec find "<request>" [--bug]` | says a request in claims and searches; parts without a formula near it get theirs on the way | translator, localizer |
| `karkas spec search "<claims>" [--why <part>]` | the search alone; `--why`: claim by claim, why a part is found or what stands in its way | no |
| `karkas spec card`, `slice`, `words` | what a part, a block or the project guarantees; the code of a part with what is around it; the dictionary | no |
| `karkas spec card <part>.G1[, ...]` | who relies on a guarantee and what has to be looked at again when it changes, asked before the change | no |
| `karkas spec holds <part> [G1] [--human \| --tested]` | looked at, still true; `--tested`: every guarantee behind its code whose tests passed on this code and notice small wrong changes | no |
| `karkas spec tests`, `suspects` | which test runs which function, and hidden links: a part that a test of a guarantee runs though nothing leads there; the parts that failing tests run and passing ones do not | no |
| `karkas spec mutants [what]` | small wrong changes, one at a time: do the tests of a guarantee notice? | no |
| `karkas spec link`, `prove <block>` | which guarantees a test checks; tests for guarantees that have none, by a tester who does not see the code | linker, tester |
| `karkas spec shrink --test <t> --base <rev>` | the smallest part of a change that makes a test fail | no |
| `karkas spec review [<range>]` | a change told by what it guarantees differently; `karkas check --base` begins with the same | no |
| `karkas spec replay`, `measure <questions>` | what the last commits would have cost to read again; how well the search finds known places | no |
| `karkas trial ...` | the measurement on real tasks (below) | yes, after a sum was allowed |

A ticket starts with the search once half of the parts have a formula (`[spec] find_from`), and a worker that changed code under a guarantee says in its report whether it still holds.
Every step that asks a model stops at `[spec] budget_usd`, between two parts, and says what is left.

## What is not worth a formula

A part no code uses, no test names and nobody changed for a year is called cold: the marking leaves it out and says so, and a person who names it gets its formula. It costs money to
describe code that nobody will look for. The rule holds only where git knows the past of the files; an entry is never cold, and in a project without an entry (a library) neither
is what its blocks show.

## What was measured without a model

Tokens to read again after one commit, the code with the heads of what is around it, median of the commits that touch a block:

| project | commits | whole blocks | the parts touched | the functions touched |
|---|---|---|---|---|
| this repository | 36 of 40 | 157,584 | 42,799 | 24,401 |
| zstd 1.5.7, cards of the bench | 29 of 60 | 30,356 | 6,780 | 4,767 |

Of all the tokens together the parts need 49 % here and 35 % in zstd. A commit of zstd touches one block, one part and one function (median). This is the user's idea in numbers: the formula of a
small part is compared and read again, the general block costs nothing. What a model needs to write the formulas in the first place is an estimate until somebody pays for it:
zstd about 2.2M tokens of input against 5.1M in the plan, this repository about 2.7M.

The graph of the functions against the calls the compiler itself sees (`gcc -O0 -fdump-ipa-cgraph`, 85 files of zstd): 4,047 of 4,257 calls between functions of the project are found,
95.1 %; the plan asks for 90 % (S1.5). What is missing goes over an include the cards have no link for, or through a macro that puts a name together. Of the 3,964 calls the graph has
157 are not among those of the compiler, most of them in functions no file uses, which the compiler skips. The comparison found two faults of the reader: after an export macro
(`LIB_API library_code get()`) the type was taken for the class of the function, 114 names in zstd, and a comment inside the value of a macro hid the rest of the line and the
declaration after it.

The same in C++, on this repository, against the calls in the objects of its debug build (379 files): 12,496 of 13,000 are found, 96.1 %. What is missing are mostly methods with everyday
names (`str`, `find`) of an object whose type is not named near the call, constructors and destructors. For the same reason 501 of the 7,882 calls the graph has into another file are none.
This comparison was made when a guarantee was missing in the formula of a group: `Engine::mark` calls `agents::mark`, and the method was taken for the function it calls, so the facade of the
engine seemed to use nothing. A namespace in front of a call now means no class around it.

A search among 1,000 parts for ten needs takes about 40 ms with 4 guarantees a part, about 75 ms with 8 (built with `-O2`, on a machine with other work); the plan asks for 100 ms (S2.3).

## The measurement on real tasks: `karkas trial`

The thresholds of the plan's gates are written down before anything runs, and the order cannot be turned round: `announce` (the plan, the prompts, the text of what is promised), `cards`
(made at an old commit, before anybody saw the tasks), `tasks` (chosen from the later commits by the announced rule), `formulas` (the tasks said in claims), `run`, `report`. Each stage is closed
with the sums of its files (readable by `sha256sum -c`); a file that changes afterwards stops the trial until the reason is written down, and the report lists the reasons.

Five sides do each task: A without anything, B Karkas as it was, G another index of the code ([CodeGraph](../specsearch/competitors.md#side-g-of-the-trial)), K an orchestrator that sees
formulas only and workers that get slices, K1 one agent with formulas and code. A run gets a repository with one commit, without what came later; one in which a side started the program of
another side does not count (others measured that an agent finds it on the computer in 26 of 28 runs). A hidden test decides; it was seen failing before the real commit and passing after it. `run` starts nothing without
`--allow-usd <sum>`, takes each run at its worst price and goes on where it stopped. The report gives each threshold as reached, missed or not measured, with intervals, and names every miss.

## What trying it on other code changed

The layer ran on small projects in C++, Python and JavaScript, on zstd, on the libraries that come with Python and npm, and on this repository, each time with a mistake put in to see
who notices it. What came out of that:

- **When a test has to be asked again.** The constants and the types a function is made with count beside the functions a test ran. A function that was only defined while its file was
  loaded did not run.
- **Whose method a call means.** `store.get()` on an object nobody can tell the type of goes to the block the card names for it; without one it goes nowhere rather than everywhere.
- **What a function and a call are.** Functions end where they end in Python, Kotlin, Scala and Perl too, and a call inside an f-string or a template string is a call.
- **What a small wrong change is.** Three more kinds: a negation left out, the two answers of a choice exchanged, an empty answer. They keep to the language of the file: of 20,000 changes
  of library code 3 could not be read any more. Arguments whose order says nothing (`min(a, b)`) are not exchanged.
- **Who has to notice it.** The tests of the guarantee, then the other tests of the block: a change in shared code often breaks another promise. Both numbers are said, the card keeps the
  first.
- **A change may run without end.** The test is stopped then, with every program it started. A test that is known runs without asking which tests there are: some runners run them all to
  answer that.
- **Python keeps compiled files by the second and the size of the source**: a change within the same second was not run at all. The copy has no such files.
- **A proof whose test is gone is told**, like a function that is gone.

## Deviations from the plan, and why

- **Parts, not blocks, carry formulas** (the user's idea, after the plan was written).
- **C++ at once.** The plan has a Python version first and a second one in C++, compared with each other. Karkas has the parser, the graph, the journal and the cost table already. The
  independent second version stays where it is worth most: a slow one, written straight from appendix A, is the oracle of the tests on 1,000 random sets.
- **Hashes of functions instead of line ranges and `git diff`.** No revision has to be known, a rename without a change is recognised by the hash, and a new function makes the part
  it belongs to stale; by line ranges new code outside every range was lost.
- **A supplier is the one of the real link**, not any part that could supply (above).
- **`cold` asks for a project with a past and an entry.** The plan's three conditions alone would call every function of a library cold that its own project does not use.
- **The trial is a command of its own** beside the older bench: its stages, sums and thresholds have nothing in common with one run of the bench.
- **A leaf that is too large is divided**; the plan only merged blocks and offered smallest cuts as a hint. The narrow places between blocks are told by `karkas hsgm` already.
- **A model gets the words around the part**, not the whole dictionary: those of its neighbours, their parents and the ones its code names.
- **Suppliers are marked before those who use them**, so that a need can be written in the words of the guarantee that meets it.
- **Lazy marking is there from the first day.** Marking everything first costs more than 24 tasks save (150 blocks of 34,000 tokens against 24 tasks of 170,000).
- **`is` between predicates of different roles** (`displays(in, inv)` is `reports(in, in)`): the plan asks for equal roles and breaks that in its own table. The roles of the more
  general predicate count, because the claim is first weakened to it.
- **States are computed, not written**: `fog` nothing is known but the code, `stub` a part without a formula, `carded`, `verified` (half of the guarantees for callers have a test),
  `human`, `cold` (nobody calls it, no test, no change for a year). Hidden links (`env`, `file`) are found by the program and not written either.
- **A test from a requirement is the work of the tester**, who never sees the code of the block already: it gets the guarantees without a test.
- **`recheck` is the card of a guarantee, `explain` an option of the search** (S2.8, S2.4): the same questions with a command and a tool less to know.
- **A hidden dependency is what nothing leads to.** The plan warns when a test of a guarantee runs a block its formula does not name. Then every helper would be named, because a formula
  lists what matters and not every call. Named is a part to which neither the code, the needs, the test's own words nor a program that runs whole lead: a callback, a registry, a global.
- **What failing tests point at is named beside the answer of the search** (S2.10.3) and does not change its order: the plan wants that measured first. The same holds for the form of the
  answer (S2.4): lines of text, JSON when asked; which of them a model reads better costs a measurement.
- **Imported code never gets a build of Karkas** (S2.5.6). `kk_run_tests` made up a CMakeLists.txt for zstd, which has a Makefile, found no tests in it and left the files behind. Now
  the commands of `karkas.toml` are used, and without one it is said that nothing was compiled.
- **`legacy` was written from the description of the first experiment.** Its program is not in the archives, so the two could not be run against each other.
- **What everybody touches is no link.** A variable of the environment or a file that more than five parts name is a custom of the project: a slice says it in one line instead of listing
  them all as neighbours.
- **Identifiers can come back.** A number is not given again while any card names it; the number of a guarantee that is gone and that nobody names may be used again.

## What it does not do

- It does not follow a call through an interface to the classes behind it: the edge ends at the interface. A formula of the interface says what every one of them must do.
- It does not prove that a formula describes the code. A model can read a bug as intended. That is what `requirement`, `test` and `human` are for, and `doubt=`.
- It does not promise that there is one right division into parts. Only the circles of calls are forced; the rest is a proposal that the program keeps stable.
- No quantifiers, no arithmetic: every comparison ends, and it ends fast.

## Not started without the user

The measurement on a repository the models do not know (S1.10), its repetition (S2.14) and the training of an own model cost money. The tools for them are here; the estimate has to be
approved first. The shop of cards needs no model: it is built ([ADR 0096](0096-the-shop-of-nodes.md)). A subscription is a decision about the product and no part of the plan.
