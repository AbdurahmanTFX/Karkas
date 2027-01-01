# web_service

## What it is for

What a web service needs around its own work, in one step: from the address of a request to who may do it.

## How it works

It takes ten blocks, and your service ties them together. A request goes through them in this order:

1. `rate_limiter`: too many requests from this address wait.
2. `router`: which code answers this method and path.
3. `sessions`: who sent it; `login` with `passwords` opens the session.
4. `permissions`: may this user do that.
5. `validator`: is what came right.
6. `idempotency`: a payment that came twice counts once.

`logger` writes down what happened without passwords, `settings` holds what differs from one server to another.

## Modes

None: it works in one way.

## Settings

None.

## Example

A new note: `router.find("POST", "/notes")`, `sessions.find(token)`, `permissions.can(user, "notes.add")`, `validator.check(note)`; only then your code runs.

The folder `example` of Python and of JavaScript has the whole of it: seventeen requests with their answers from 200 to 429, a session that ends and
a crowd that has to wait.
There is none in C++: the block passwords has no code in it.

## What it does not do

- It is no server: it opens no port, speaks no HTTP and has no HTTPS.
- It has no database.
- It has no code of its own: each block of it can be taken alone as well.
