# settings

## What it is for

Holds the settings of a program: known names, values that fit, a default for each. A file somebody changed by hand cannot break it.

## How it works

Name every setting with its default when you make it. `get(name)` gives the value, `set(name, value)` answers false when the name is unknown
or the value does not fit, `reset(name)` goes back to the default. `save()` gives a text with what differs from the defaults, `load(text)`
reads it and returns what was wrong in it; the rest counts.

Python and JavaScript: a value has the type of its default, the text is JSON. C++: a value is a text, a function says whether it fits, the
text has a line `name = value` for each.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| defaults | - | every name with its default |
| fits | none | for a name: a function that says whether a value is right |

## Example

Values that fit and one that does not, then a file with two wrong entries.

## What it does not do

- It touches no file: it gives and takes a text, saving it is yours (the block save_file does it safely).
- It draws no window for the settings.
- It has no locks: with several threads the caller holds one.
