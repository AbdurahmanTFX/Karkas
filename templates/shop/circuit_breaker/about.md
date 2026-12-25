# circuit_breaker

## What it is for

Keeps a program from waiting for a service that is down. After some failures in a row calls are refused at once; after a pause one
call tries whether the service is back. For anything behind a network: a payment service, a mail server, a database.

## How it works

One breaker for one service. Before a call ask `allow()`; at `False` do not call, answer with what you have. After a call that was
allowed say what came of it: `success()` or `failure()`. A trial call that never says so is followed by another one after the same pause.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| failures | - | how many failures in a row stop the calls |
| pause | - | seconds until one call may try again |
| clock | the steady clock | a function that says the time in seconds; tests give their own |

## Example

A service that is down for a while is called twelve times; the example has its own clock, so it takes no time.

## What it does not do

- It makes no call itself and knows no network: it only says whether to call.
- It has no locks: with several threads the caller holds one.
