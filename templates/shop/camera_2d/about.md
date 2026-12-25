# camera_2d

## What it is for

Decides which point of the world a 2D game shows while the player moves. A platformer, a shooter seen from above, a map that
follows a marker: whatever has one point to follow and a picture smaller than the world.

## How it works

Call `update(player, dt)` once a frame, after the player has moved. It returns the point that belongs in the middle of the
picture. Draw everything moved by `half of the picture - that point`. The first call stands on the player at once.

- `set_mode(mode)` changes the mode while the game runs; the picture goes over without a jump.
- `set_bounds(level)` keeps the picture inside the level; without a level there are no borders. A level smaller than the picture
  stands in its middle. New borders count from the next update on, at once: call it when the level changes, not in the middle of it.

In JavaScript the names are `setMode` and `setBounds`.

## Modes

- `rigid`: the player is always in the middle. For puzzles and pixel art.
- `lag`: the camera stays behind, at most `lag`, and catches up with `speed`. One feels the speed of the player.
- `smooth`: the camera comes near without jerks, half of the way in each `half_life`. It looks the same at 30 and at 240 frames a second.

## Settings

| Name | Default | What it is |
|---|---|---|
| view | 0 x 0 | width and height of the picture, in units of the world; needed for the borders |
| mode | rigid | the mode it begins with |
| lag | 80 | mode lag: how far behind it may be, in units of the world |
| speed | 200 | mode lag: how fast it catches up, units a second |
| half_life | 0.15 | mode smooth: seconds for half of the way, more than 0 (`halfLife` in JavaScript) |
| change | 0.3 | seconds from one mode to another; 0: at once |

Points are a pair in Python, `{ x, y }` in JavaScript, and in C++ any type with `x` and `y`: `SDL_FPoint`, `sf::Vector2f`, `glm::vec2`.
A wrong setting, mode or level is an error at once: `ValueError`, `RangeError`, `std::invalid_argument`.

## Example

The folder `example` of each language is a program without a window: a player runs through a level, the modes change, and every line
shows where the player and the camera are.

## What it does not do

- It draws nothing and knows no graphics library: whoever draws moves the picture.
- It knows no depth, turning, zoom or shaking of the picture.
- It follows one point. For two players give it the point between them.
