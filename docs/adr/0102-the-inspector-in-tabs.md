# 0102 — The inspector in tabs, the promises of a block in one place

Status: accepted, 2026-12-25 (amends ADR 0095)

## Context

The inspector showed nine sections one below the other. Of a usual block two or three fitted on the screen: who looked for the pins scrolled past the ports, the history and the text for the agents. What a block guarantees
stood in two sections far from each other, "Guarantees" and "Parts and formulas", and the second name said nothing to somebody who does not know ADR 0095. The user asked for tabs across the top and for the other name.

## Decision

1. **Four tabs under the name of the block**, in this order: Files; Block (what it guarantees, its ports, its history); Conditions (whose block it is in a team, remarks and requests, what the agents see, what is
   pinned); Code (the card as text, and its editor). Name, state, purpose and the buttons stay above them. The window remembers the tab, and each tab its place.
2. **"Parts and formulas" is called "Formal promises"** and is a page of the guarantees, beside "In words". One place says what a block promises, in the words of its card and in claims a program compares. A group has no
   words of its own and shows the second page only.
3. **A number says what waits**: unanswered remarks at "Conditions", parts whose code changed since at "Formal promises". Counts that ask for nothing are grey.
4. **The files stand folder by folder**, without the way to the block in front of each name. A group lists the blocks inside.
5. The project, shown while no block is selected, has two tabs of the same kind: the project, and the conditions for all its blocks.
6. The text "what the agents see" is made only while its section is open: it costs time for each block one walks over.

## Rejected

- Icons instead of words, to save width: four icons one has to learn. The words fit down to 230 pixels, below that they move closer and are cut.
- One tab for each of the nine sections: they do not fit, and what is read together would be apart.
- To keep "Parts and formulas" as a tab of its own: the user asked for one place, and so does the matter.

## Consequences

- The history has moved to "Block", closed. It was not named in the request; a tab of its own would be empty for most blocks.
- `formula` stays the word of the code, of the cards and of the command line (`karkas spec`), as ADR 0095 has it: only the window speaks to people who never read it.
