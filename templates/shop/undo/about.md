# undo

## What it is for

Undo and redo for an editor of anything: a text, a drawing, a level of a game.

## How it works

Begin with the first state; after each change of the document `push(state)` its new one. `undo()` gives the state before, `redo()` the one that
was undone, nothing at the end of the way. `state()` is the present one. A new state after an undo drops what was undone. A state is kept as it
is given: in Python and JavaScript make a new object for a new state. In C++ it is `History<State>` for any type.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| first | - | the state it begins with |
| limit | 100 | steps back that are possible, the oldest goes |

## Example

Three words are typed, two undone, one brought back, another one typed.

## What it does not do

- It keeps whole states, no differences: for a large document share the parts that did not change.
- It does not join small steps: push once a word, not once a letter.
- It writes no file: the history ends with the program.
