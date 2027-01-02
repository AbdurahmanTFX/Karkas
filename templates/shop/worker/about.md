# worker

## What it is for

What a program that works in the background needs so that no work is lost, in one step.

## How it works

It takes six blocks, and your program ties them together:

- `scheduler` says when: every hour, or in ten seconds.
- `job_queue` holds the work until it is done, also when a worker falls silent.
- `retry` makes a call again that failed for a moment.
- `circuit_breaker` stops calling a service that is down for longer.
- `outbox` keeps the results until their receiver has them.
- `logger` writes down what happened.

## Modes

None: it works in one way.

## Settings

None.

## Example

In a loop: `scheduler.run()`, then `job_queue.take()`; do the job inside `retry`, put the result into `outbox`, say `job_queue.done(taken)`.

The folder `example` of each language has the whole of it: reports are made and sent, the disk is busy at times, the receiver does not answer for
a while, and every report arrives once and in its order.

## What it does not do

- It starts no process and no thread.
- In memory a restart loses the jobs: take the code of `job_queue` on SQLite where that matters.
- It has no code of its own: each block of it can be taken alone as well.
