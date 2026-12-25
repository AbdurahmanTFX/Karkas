# idempotency

## What it is for

Makes a request that came twice count once: a payment whose button was pressed again, an order sent anew after the network broke.

## How it works

The one who asks sends a key of its own with each request. `run(key, request, call)` calls once and keeps the answer; the same key later gets
that answer and nothing runs. The same key with another request is refused: an error `Conflict` in Python and JavaScript, `How::conflict` in
C++. A call that failed is not kept, it may come again. `size()` says how many answers are kept. In C++ it is `Idempotency<Answer>` for any type.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| ttl | - | seconds an answer is kept |
| clock | the clock of the computer | a function that says the time in seconds |
| path | in memory | only on SQLite: the file, one for all processes |

## Example

A payment comes twice, then its key comes with another sum.

## What it does not do

- It makes no keys: whoever asks makes one and keeps it for the repeat.
- In memory a restart forgets the answers: take the code on SQLite where that matters.
- It has no locks: with several threads the caller holds one.
