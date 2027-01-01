# rate_limiter

## What it is for

Lets so many requests a second pass for each user, address or key, and tells the others how long to wait. For a site, a bot, an API that
must not be flooded.

## How it works

Before the work ask `take(key)`: 0 means go on, any other number is the seconds to wait, and then nothing was taken. A key that has rested
may send `burst` requests at once. Keys do not touch each other, and a key that has rested is forgotten; `size()` says how many are known.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| rate | - | requests a second |
| burst | - | requests at once after a rest |
| clock | the clock of the computer | a function that says the time in seconds |
| path | in memory | only on SQLite: the file all processes of a server share |

With a `rate` that is not more than 0 or a `burst` below 1 a key would soon pass never again. It is an error at once: `ValueError`, `RangeError`,
`std::invalid_argument`. On SQLite `burst` has an end as well.

## Example

Ann sends five requests at once, Bob one; two pass a second.

## What it does not do

- It refuses nobody itself: what a refused request gets is your answer.
- It does not wait and has no queue for those that came too early.
- It has no locks: with several threads the caller holds one.
