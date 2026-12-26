# pager

## What it is for

Gives a long list out page by page: a feed, a table, an answer of an API. Nothing is shown twice or left out when the list changes meanwhile.

## How it works

`page(items, key, after, size)` gives a page and `next`. Ask for the following page with `after` = `next`; when there is no `next` this was the
last one. A page begins behind a key and not at a number, so an item that comes or goes earlier moves nothing. The list is sorted by the key,
and each item has a key of its own.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| size | 20; in C++ always given | items asked for, at least 1 are given |
| MOST, kMost | 100 | the most items on a page, whatever is asked for |

## Example

Pages of two; between them the first item goes and another one comes.

## What it does not do

- It does not sort the list and does not check that it is sorted.
- It cannot jump to page 17: it goes from page to page.
- It asks no database: there do the same with "where key > after order by key limit size".
