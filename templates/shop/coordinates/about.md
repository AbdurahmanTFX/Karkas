# coordinates

## What it is for

Joins two parts of a program that mean different things by a point. A physics library where y goes up and a window where it goes down; a
click in pixels and a camera that wants parts of the picture.

## How it works

Three functions, nothing is kept between the calls.

- `flip_y(place, height)` turns y the other way in a picture of this height. The same call turns it back.
- `to_share(place, size)` says where a place is as parts of the width and height, 0 to 1. `size` is width and height.
- `from_share(share, size)` is the way back. With the size of another picture it gives the place at the same part of that one.

In JavaScript the names are `flipY`, `toShare` and `fromShare`. A place outside of the picture stays outside: nothing is cut.

## Settings

None. A point is a pair in Python, `{ x, y }` in JavaScript, and in C++ any type with `x` and `y`: `SDL_FPoint`, `sf::Vector2f`, `glm::vec2`.
For whole pixels remember that a row has a width: the middle of row 0 is y = 0.5. `to_share` and `from_share` need a point with fractions.

## Example

A ball of a world where y goes up is drawn in a window, and a click there is found in a small map of the same level.

## What it does not do

- It knows no turning, zoom or depth: that is a matrix.
- It does not know which way your library counts: read it there once.
