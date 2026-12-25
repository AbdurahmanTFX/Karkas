"""Turns a point of a picture: y up or down, units of the picture or parts of its size.

x, y = flip_y((body.x, body.y), 600)  # from a world where y goes up to a window 600 high
"""

_NO_SIZE = "a picture without width or height has no parts"


def flip_y(place, height):
    """`place`: (x, y) in a picture of this height. The same place with y going the other way."""
    x, y = place
    return (x, height - y)


def to_share(place, size):
    """`size`: (width, height). The place as parts of them, 0 to 1 inside of the picture."""
    width, height = size
    if not (width > 0 and height > 0):
        raise ValueError(_NO_SIZE)
    return (place[0] / width, place[1] / height)


def from_share(share, size):
    """The place at these parts of a picture of this size."""
    width, height = size
    if not (width > 0 and height > 0):
        raise ValueError(_NO_SIZE)
    return (share[0] * width, share[1] * height)
