# outbox

## What it is for

Keeps messages until the other side has them, also when the network is gone or the program is closed: a chat, orders of a shop, reports to
a server.

## How it works

`add(message)` stores the message first and gives its number after. `send(deliver)` calls `deliver` for one after the other until one is not
taken (false or an error) and says how many went; that one stays first. `waiting()` counts the rest. What `store` wrote is handed over as
`stored` at the next start. JavaScript waits for a `deliver` that is async; in Python such a one is an error. In C++ it is `Outbox<Body>` for any type.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| store | - | writes the whole list of what waits, before it returns |
| stored | empty | what the last run left |

## Example

The network breaks after the first message; after a restart the rest goes.

## What it does not do

- It opens no connection and no file: `deliver` and `store` are yours.
- A message may arrive twice after a crash, with the same number. After a restart with nothing left the numbers begin at 1 again: for a receiver that
  remembers them for longer put a mark of your own into the message.
- It does not try again by itself: call `send` when the network is back.
