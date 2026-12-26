# validator

## What it is for

Checks what came from outside (a form, a file, a request) before the program works with it, and tells everything that is wrong at once.

## How it works

Describe every field once: its kind, its limits, whether it may be missing, a test of your own. `check(record)` gives the problems, each a
field and a code (missing, unknown, kind, small, large, form), or an empty list. A field nobody described is a problem too. Make the texts
for people from the codes.

Python and JavaScript check a dictionary or an object, C++ a record of texts, as a form or a file gives them. Kinds: text, whole, number and
yes_no (`yesNo` in JavaScript, `Kind::YesNo` in C++).

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| kind | - | text, whole, number or yes_no |
| required | true | whether it must be there |
| least, most | none | the limits of the number, of a text its length |
| test | none | a function of your own, asked last |

## Example

A form that is right and one with five things wrong.

## What it does not do

- It changes nothing: it does not trim, convert or fill in defaults.
- It looks at one level: a record inside a record gets a validator of its own.
