# logger

## What it is for

Writes what a program does, one line a message, without passwords in it. The last lines stay in memory: put them into the report when
something breaks.

## How it works

Give it a `sink`, a function that writes one line: to a file, to the screen, to a service. `log(level, message, fields)` puts the time,
the level, the message and the fields into one line. Levels: debug, info, warn, error. `last()` gives the last lines of every level, also
those the sink did not get. A sink that fails disturbs nobody. In C++ the fields are pairs of texts, in JavaScript an object, in
Python named arguments: a field cannot be called `self`, `level` or `message` there. Values are texts, numbers, `true` and `false`: an object is
written as its language writes it, with what is secret in it. A level nobody knows is an error. A name or a value with a space or a quote stands in quotes.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| level | info | the least that reaches the sink |
| keep | 100 | how many lines `last()` has |
| secrets | password, secret, token, key | the value of a field is hidden when its name contains one of them, in big letters or small ones (in C++ of Latin letters) |
| now | the time in UTC | a function that gives the time as a text |

## Example

A sign-in with a password among the fields, a message that tries to forge a second line, and the last lines after an error.

## What it does not do

- It opens no file and turns none over: the sink does.
- It hides fields by their names only: a password inside the message, or inside of an object given as a value, is written.
- It has no locks: with several threads the caller holds one.
