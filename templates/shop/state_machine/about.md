# state_machine

## What it is for

Moves a thing from state to state only by the ways a table names: an order that is paid, sent and delivered, a door, a figure in a game.

## How it works

Give it the state it begins with and the table: in this state this event leads to that state. `fire(event)` moves and answers true; an event
that does not fit changes nothing and answers false. `can(event)` asks without moving, for a button that is grey. `state()` says where it is.
A listener hears of every change once, after it happened, and may fire the next event.

The table: Python `{("new", "pay"): "paid"}`, JavaScript `{ new: { pay: 'paid' } }`, C++ `{{{"new", "pay"}, "paid"}}`.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| start | - | the state it begins with |
| table | - | state and event, and the state they lead to |
| listener | none | hears (from, event, to) of every change |

## Example

An order from new to delivered; what does not fit is refused.

## What it does not do

- It stores nothing: keep `state()` with your order and begin with it again.
- It knows no conditions beside the state: ask them before you fire.
- It has no locks: with several threads the caller holds one.
