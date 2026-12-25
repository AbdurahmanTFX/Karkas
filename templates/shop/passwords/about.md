# passwords

## What it is for

Makes the text a password is stored as and checks a password against it. Whoever steals the list of these texts has no passwords.

## How it works

When somebody chooses a password store what `make(password)` gives, never the password. At a sign-in ask `check(password, stored)`. When it
said yes and `outdated(stored)` too, make the text anew: computers grow faster, and old texts were made with less work. The text says itself
how it was made. In JavaScript `make` and `check` answer with a promise.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| cost | 17 | how much work a check is: one more is twice as long and twice the memory; 17 is about 0.3 s and 128 MB |

The code on Argon2id has its own numbers at the top of the file and needs the library named in the card.

## Example

A password is stored, checked, and a text made with less work is found out.

## What it does not do

- It does not say whether a password is a good one.
- It counts no attempts: a sign-in needs a limit besides (the block rate_limiter).
- It stores nothing.
