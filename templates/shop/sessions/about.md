# sessions

## What it is for

Remembers who is signed in: a sign-in gives a random token, the browser sends it back with every request.

## How it works

`open(user)` gives a token of 32 random bytes. `find(token)` gives the user and counts as a use, nothing when the session is over.
`close(token)` signs out, `close_all(user)` (`closeAll` in JavaScript) signs out everywhere, after a new password for example. `size()` counts
the sessions kept. A session ends when nobody used it for a while, and after its longest time in any case. In C++ it is `Sessions<User>` for a
user of any type.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| idle | - | seconds without a use until a session ends |
| longest | - | seconds until a session ends in any case |
| clock | the clock of the computer | a function that says the time in seconds |
| tokens | 32 random bytes | only for tests: where tokens come from |
| path | in memory | only on SQLite: the file, one for all processes |

## Example

A phone and a computer of Ann: one falls asleep, both are signed out.

## What it does not do

- It checks no password: that comes before (the blocks passwords and login).
- It sets no cookie: send the token as HttpOnly, Secure and SameSite.
- In memory a restart signs everybody out: take the code on SQLite where that matters.
- It has no locks: with several threads the caller holds one.
