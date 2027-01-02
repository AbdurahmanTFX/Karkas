# fixed_step

## What it is for

Makes a game or a simulation run the same on a fast and on a slow machine: the time of the frames is turned into even steps.

## How it works

Once a frame call `advance(elapsed)` with the seconds since the last one; it says how many steps to make now, 0 too. Then draw. `blend()`
says how much of the next step has passed: draw between the last two states by it and the movement is smooth at any frame rate.

## Modes

None: it works in one way.

## Settings

| Name | Default | What it is |
|---|---|---|
| dt | - | seconds of one step: 1/60 |
| most | 5 | steps after one frame at most; what a long halt left behind is dropped |

A step that does not take more than 0 seconds and a `most` below 1 are an error at once: `ValueError`, `RangeError`, `std::invalid_argument`.

## Example

A ball at 2 m/s in frames of uneven length, one of them a halt of three seconds.

## What it does not do

- It measures no time and does not wait: the frame time comes from your window library.
- It knows nothing of what a step does: moving things is your code.
