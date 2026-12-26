# outbox

## What it is for

Keeps messages until the other side has them, also when the network is gone or the program is closed: a chat, orders of a shop, reports to
a server.

## How it works

`add(message)` stores the message first and gives its number after. `send(deliver)` calls `deliver` for one after the other until one is not
taken (false or an error) and says how many went; that one stays first. `waiting()` counts the rest. What `store` wrote is handed over as
`stored` at the next start. In C++ it is `Outbox<Body>` for any type.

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
- A message may arrive twice after a crash: the receiver tells by its number.
- It does not try again by itself: call `send` when the network is back.
