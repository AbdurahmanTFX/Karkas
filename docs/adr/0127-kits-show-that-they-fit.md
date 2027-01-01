# 0127: A kit shows that its blocks fit together

Date: 2027-01-01. Status: accepted.

## Why

18 blocks of the library had no newer version since the rules of ADR 0125. The check found nothing in them. Read by hand, 15 did not keep the rules: a
card said `run() -> float` where nothing may come back, nothing told what a function that is handed over has to answer, and the four kits had
no program that shows their blocks together, although the rules ask every block for an example.

## Decision

1. **A kit has an example**: `<language>/example/`, in each language all blocks it brings have code in. It names every block it takes; `check`
   refuses a kit without one. It has no other code, as before.
2. **`karkas shop verify <kit>`** lays the blocks into an empty project, puts the example beside them (`blocks/<kit>/example`) and runs it. Nothing is
   written into the card: there is no code of the kit to change, so nothing is measured.
3. **A kit counts as a taker** (it did not in ADR 0125): a new version of a block is tried by the examples of the kits that bring it, and a kit is published
   only when its examples run.
4. **An answer that may be missing is said**: the C++ header gives `std::optional`, the card a plain value and no note: refused. Python and JavaScript have no
   types to be read, there the author has to know it.
5. **Nothing new on a card**: Karkas 0.5.0 takes these kits. The catalogue gives a kit no language of its own, as before: the site tells a kit by that.
6. **Wrong settings are an error at once** in `rate_limiter` and `fixed_step`, as in `camera_2d` and `colors`. No function was changed or taken away.
7. **An example has to notice a broken block**: it compares what every block of the kit did, and ends after a while when one does nothing. Each block of
   the four kits was broken in one way or more, 39 in all, in Python; each time the program of the kit ended with an error. The programs in JavaScript
   and in C++ compare the same, they were run with the whole blocks only.

## Consequences

- `shop verify` of a block of a kit runs one more program a language, in C++ one more build of up to six blocks.
- `web_service` has no example in C++: `passwords` has no code in it.
- What a note says is not checked against the code. Whether the words are right is seen by whoever reads.
