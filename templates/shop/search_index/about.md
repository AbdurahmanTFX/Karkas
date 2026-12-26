# search_index

## What it is for

Finds texts by words while the user types: notes, goods of a shop, messages. The last word may be unfinished.

## How it works

`add(id, text)` puts a text in, in place of the older one of this id; `remove(id)` takes it out. `find(query)` gives the ids of the texts that
hold every word of the query, those that hold them more often first. Capital and small letters and the signs around words do not count. In C++
it is `SearchIndex<Id>` for an id of any type.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| path | in memory | only on SQLite: the file, one for all processes |

## Example

Three notes in two languages and a query that grows letter by letter.

## What it does not do

- It knows no grammar: "mouse" does not find "mice".
- It forgives no wrong letters.
- It gives ids, not the texts: those are yours.
