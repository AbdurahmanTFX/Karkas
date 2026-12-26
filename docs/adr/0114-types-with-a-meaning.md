# 0114 — Types with a written meaning, and ready blocks that turn one into another

Status: accepted, 2026-12-26 (C-0100)

## Context

Since ADR 0106 a ready block takes any type, so the name of a type stands in nobody's way. What it means does: two blocks speak of a point, for one y goes down, for the other up; one gives a colour as bytes, the other wants numbers. The compiler is
content and the picture is upside down. The plan of the library asked for a list of common types and a translator.

## Decision

1. **A common type is a meaning, no code**: `templates/shop/types.ksl` says for each what it is, with its unit and its direction, and how each language writes it. A type means one thing for ever; another meaning is another type. The list begins with
   what a game or a drawing needs: points with y down, y up and as parts of the picture, a rectangle, seconds, colours as numbers, bytes and text.
2. **A block says what it speaks** where its data have a unit or a direction: `in update.player point_down`, `out update point_down`. Most blocks have nothing to say: a cache keeps any value.
3. **A translator is an ordinary block** with tests and a line `turn point_up point_down flip_y`; `loses <what>` says what does not come back. There are two: `coordinates` and `colors`.
4. **The way is found by a program**: `karkas shop join camera_2d.update map.show.place`, or two types; the assistant asks the same by `kk_shop(join=...)`. A way that loses nothing goes before a shorter one that does. What loses something is
   said with the word to ask the human. Where there is no way, it says what to write once.
5. **The code between two blocks is still written by whoever joins them**, a person or a model. Karkas puts no translation in by itself.

## Consequences

- The list comes with the program, not with the library in the internet: a new type needs a new version. It should stay short.
- That two blocks do different things with the same type no list tells.
