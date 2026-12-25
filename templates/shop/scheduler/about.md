# scheduler

## What it is for

Calls things at their time, once or again and again: save every five minutes, close a door in ten seconds, ask a server every hour. The
program stays in charge: nothing happens behind its back.

## How it works

`at(time, call)` and `every(period, call)` give a number, `cancel(number)` takes it back. `run()` calls whatever is due, the earliest first,
and answers how many seconds nothing will be due: sleep so long, or call `run()` once a frame. After a long sleep a repeated call happens
once and keeps its beat. A call may add and cancel others. An error of a call comes out of `run()`; those behind it are called next time.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| clock | the steady clock | a function that says the time in seconds; `at` takes a time of this clock |

## Example

Tea after three seconds and a tick every two; the example has its own clock.

## What it does not do

- It starts no thread and does not wait: the program calls `run()`.
- It forgets everything when the program ends; work that must not be lost belongs into a queue.
- It knows no calendar: "every Monday at nine" is yours to compute.
