# event_bus

## What it is for

Lets parts of a program hear of what happened without knowing each other: a file was saved, a level is won, the price changed.

## How it works

`on(topic, listener)` joins and gives a number, `off(number)` leaves. `emit(topic, event)` calls every listener of the topic in the order they
joined, at once, and returns the errors of those that failed. A listener may join or leave others while an event is delivered: a new one hears
the next event. In C++ it is `EventBus<Event>` for an event of any type; use one bus for each kind of event.

## Modes

None: it works in one way.

## Settings

None.

## Example

Three listeners, one of them fails, one leaves.

## What it does not do

- It has no queue: `emit` returns when every listener is done.
- It remembers nothing: who joins later does not hear what was.
- It does not wait for a listener that is async in JavaScript.
- It has no locks: with several threads the caller holds one.
