# data_table

## What it is for

A list on a page of the web that people look through: notes, orders, users. Press a title to sort, a row to choose it.

## How it works

`show(place, rows, columns, options)` draws the table into the element `place`. `rows` are objects, a column names the field it shows and its
title; `text(value, row)` makes another text of a value, a date for instance, and is never read as HTML. After a change call `update(rows)` with all of them: the order,
the page and the chosen row stay where they can. `onChoose(key, row)` tells the program which row was pressed.

With the keyboard: the arrows go from row to row, Home and End to the first and last one of the page, PageUp and PageDown turn it, Enter or
Space choose. On a page made with React use the component `DataTable` with `rows`, `columns` and the same options; `key` is `keyOf` there.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| key | the field `id` | what tells one row from the others; a row without one cannot be chosen |
| size | 20 | rows on a page; when all fit there are no buttons |
| sorted | - | `{ field, down }`: the order to begin with, else as the rows come |
| chosen | - | the key of the row that is chosen to begin with |
| onChoose | - | called with the key and the row |
| label | Table | what the table is, for a screen reader |
| words | English | `{ empty, back, next, page: (now, all) => text }` |

The look comes from the page: font and colour are its own, `--table-line`, `--table-chosen`, `--table-hover` and `--table-focus` set the rest.

## Example

Notes in a table: sorted by their length, one of them chosen. Open `example/index.html` over a local server.

## What it does not do

- It loads nothing: the rows are handed to it, all of them. Thousands are fine, one page is drawn.
- It changes no value: a form or a dialog does that.
- It searches nothing: hand it the rows that fit, the block search_index finds them.
