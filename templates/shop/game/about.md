# game

## What it is for

What a game needs around its own rules, in one step.

## How it works

It takes six blocks, and your game ties them together:

- `fixed_step` makes the game go in even steps at any frame rate.
- `scheduler` calls what is due: the next wave, the end of a shield.
- `state_machine` leads from menu to game to pause, and a figure from standing to jumping.
- `object_pool` keeps bullets and sparks for their next use.
- `event_bus` tells sound and score what happened.
- `save_file` keeps the saved game and its copy.

## Modes

None: it works in one way.

## Settings

None.

## Example

Each frame: `fixed_step` says how many steps to make; in a step call `scheduler.run()` with the clock of the game, move everything, and draw once after them.

The folder `example` of each language has the whole of it: an arcade without a picture, where enemies come, shots fly, a pause stops the timers
and the score is saved.

## What it does not do

- It draws nothing, plays no sound and reads no keys.
- It knows no physics; the camera of a 2D game is the block camera_2d.
- It has no code of its own: each block of it can be taken alone as well.
