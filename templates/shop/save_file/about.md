# save_file

## What it is for

Saves a text into a file so that a crash or a full disk in the middle never costs what was there. For documents, settings, a saved game.

## How it works

`save(path, text)` writes beside the file and puts it in place in one step; the one before stays as `<path>.bak`. A save that fails leaves
the file as it was: an error in Python and JavaScript, `false` in C++. `load(path, good)` reads the file, and the copy when the file is gone
or `good` says no to its text (`false` or an error); when neither will do there is nothing (`None`, `undefined`, an empty `optional`).

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| path | - | the file; `<path>.tmp` and `<path>.bak` beside it belong to the block |
| good | every text | says whether a text that was read is whole |

## Example

Two saves into a folder for the time of the example; then the file is damaged and the copy comes.

## What it does not do

- It keeps one copy, no history.
- It does not keep two programs from saving at once: the last one counts.
- In C++ it cannot make the disk write at once: after a power cut the newest save may be lost, the one before is not.
