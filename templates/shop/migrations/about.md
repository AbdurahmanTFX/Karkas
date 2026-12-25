# migrations

## What it is for

Lets a new version of a program open what an old one stored: settings, a saved game, a database.

## How it works

Give it the steps in order: the first makes version 1 out of version 0, the next version 2 out of 1. `today()` is the version they lead to.
`run(version, data, save)` does the steps from the version of the data on and calls `save(version, data)` after each. A step that fails leaves
the data of the last good version, saved as such; data of a newer program is refused and not touched. Never change a step that was published:
add one.

Python and JavaScript: the data of today comes back, a failure is an error. C++: `Migrations<Data>` for any type gives a `Result` with
`done`, `version` and `data`.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| steps | - | the steps, from the oldest version on |
| save | - | writes the data together with its version |

## Example

Notes of version 0 are brought to version 2; notes of version 9 are refused.

## What it does not do

- It does not go back to an older version.
- It does not find out the version: store the number beside the data.
