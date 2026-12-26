# retry

## What it is for

Makes a call that failed again, with growing waits. For what fails now and then and works a moment later: a request over a network, a
file another program holds.

## How it works

`retry(call, options)` calls until it works and returns the result. The waits double up to the longest one; half of each wait is left to
chance, so callers that failed together do not come back together. When no attempt is left the last error comes back, and an error that is
final (a wrong password, a page that is not there) comes back at once.

Python: an exception is a failure, `final` is a list of exception classes. JavaScript: the call may be async, `final(error)` answers true or
false. C++: the call returns an `Attempt` with `ok`, `error` and `final`, and `retry` an `Outcome`.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| attempts | 5 | how often it is called at most |
| first | 0.1 | seconds before the second attempt, then twice as long each time |
| longest | 10 | the longest wait in seconds |
| final | none | errors that are not tried again |
| sleep, chance | the real ones | for tests: how it waits and where chance comes from |

## Example

A server that answers at the third attempt, one that never does, and an error that is final.

## What it does not do

- It does not know whether a call may be made twice: do not repeat a payment without a key that makes it safe.
- It does not end a call that hangs: give the call a time limit of its own.
