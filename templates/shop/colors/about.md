# colors

## What it is for

Joins parts of a program that write a colour in different ways: a graphics library with numbers from 0 to 1, a window library with bytes, a
settings file or a web page with `#ff8800`.

## How it works

Bytes are the middle: everything is turned into them and out of them. Nothing is kept between the calls.

- `to_bytes(color)` and `from_bytes(bytes)`: numbers from 0 to 1 and whole numbers from 0 to 255.
- `to_text(bytes)` and `from_text(text)`: `#ff8800`, with an opacity `#ff880080`. The short `#f80` is read too, big letters as well.

In JavaScript the names are `toBytes`, `fromBytes`, `toText` and `fromText`. From numbers to a text it is `to_text(to_bytes(color))`.

## Settings

None. A colour is `(r, g, b, a)` in Python, `{ r, g, b, a }` in JavaScript, and in C++ any type with `r`, `g`, `b` and `a`, `SDL_Color` for one:
`colors::from_text<SDL_Color>("#ff8800")`. Without another type it is `colors::Color` and `colors::Bytes`. Where the opacity is left out in
Python and JavaScript it is full. A wrong colour is an error at once: `ValueError`, `RangeError`, `std::invalid_argument`.

## Example

An accent colour out of a settings file is made numbers for a shader, made half as bright and written back.

## What it does not do

- It knows no other room of colours than sRGB and mixes none.
- It knows no names of colours: red, orange.
