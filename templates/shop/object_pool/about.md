# object_pool

## What it is for

Keeps things that are dear to make for their next use: bullets and sparks of a game, connections, large buffers.

## How it works

`take()` gives a thing that was given back, or makes one; nothing when the limit is in use. `give(object)` takes it back and cleans it, so it
comes as new the next time; a thing given twice or not taken here is refused (false). `size()` counts those made so far. In C++ it is
`ObjectPool<Object>` for any type, and the pool owns the objects.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| most | - | the most objects at a time |
| make | - | makes one |
| clean | - | makes a used one as new |

## Example

A game with two bullets at a time.

## What it does not do

- It does not take back by itself: what is not given back stays in use.
- It does not wait for a free one.
- It has no locks: with several threads the caller holds one.
