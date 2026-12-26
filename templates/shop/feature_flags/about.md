# feature_flags

## What it is for

Switches something new on for a part of the users first: a tenth, then a half, then all. Also for an experiment with two groups.

## How it works

`set(flag, share)` says for which share a flag is on, `enabled(flag, user)` whether it is on for this user. The answer is computed from
the two names, so nothing about a user is stored, every server gives the same one, and who is in stays in when the share grows. Two flags
choose different users. The C++, Python and JavaScript of this block give the same answers.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| share | - | 0: off, 1: on for all, 0.1: for a tenth of the users |
| user | empty | whatever names a user and does not change: an id, not an e-mail |

## Example

A new page goes from none to a tenth, a half and all of a thousand users.

## What it does not do

- It stores the shares only while the program runs: read them from your settings at the start.
- It counts nothing: how an experiment went is measured elsewhere.
