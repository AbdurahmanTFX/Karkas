# job_queue

## What it is for

Holds work for later: pictures to shrink, letters to send, reports to build. Nothing is lost when a worker fails or falls silent.

## How it works

`add(job, urgency)` puts a job in, `take()` gives the most urgent one, among equals the oldest. The worker says `done(taken)` or
`failed(taken)`; a failed job comes again behind its equals. A worker that says nothing in time loses the job to the next one, and its late
answer counts for nothing (false). When the attempts are used up the job lies in `dead()`. `size()` counts what waits and what is being done.
In C++ it is `JobQueue<Job>` for any type.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| attempts | - | how often a job is given at most |
| time | - | seconds a worker has to answer (`time_to_answer` in Python) |
| clock | the clock of the computer | a function that says the time in seconds |
| path | in memory | only on SQLite: the file, one for all processes |

## Example

Three jobs, one of them always fails, one worker falls silent.

## What it does not do

- It starts no workers: your program takes the jobs and does them.
- A job may be done twice when a worker is slow: make it so that this does no harm.
- It has no locks: with several threads the caller holds one.
