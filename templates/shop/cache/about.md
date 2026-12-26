# cache

## What it is for

Keeps what took time to compute or to fetch, so that the next one who asks gets it at once: pages, pictures, answers of a server.

## How it works

`put(key, value)` keeps, `get(key)` gives the value or nothing, `remove(key)` drops it, `size()` counts what is alive. There are never more
entries than the limit: what is over its time goes first, then what nobody asked for the longest. In C++ it is `Cache<Key, Value>` for any types.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| limit | - | the most entries |
| ttl | 0 | seconds an entry lives, 0: until it is pushed out |
| clock | the clock of the computer | a function that says the time in seconds |
| path | in memory | only on SQLite: the file, one for all processes |

## Example

Two places, three pages, and an entry that grows old.

## What it does not do

- It does not compute what is missing: ask, and put it there yourself.
- It does not know when the truth changed: remove an entry when you change what it came from.
- It has no locks: with several threads the caller holds one.
