"""Turns a colour from numbers of 0 to 1 into bytes and into the text #rrggbb, and back.

r, g, b, a = from_bytes(from_text("#ff8800"))  # 1.0, 0.533, 0.0, 1.0
"""

DIGITS = "0123456789abcdef"


def to_bytes(color):
    """`color`: (r, g, b) or (r, g, b, a), each from 0 to 1. The same as whole numbers from 0 to 255."""
    return tuple(int(255 * (min(part, 1) if part > 0 else 0) + 0.5) for part in _whole(color, 1))


def from_bytes(color):
    """`color`: (r, g, b) or (r, g, b, a), each from 0 to 255."""
    return tuple(part / 255 for part in _whole(color, 255))


def to_text(color):
    """`color`: bytes. The text is "#rrggbb", with an opacity below 255 "#rrggbbaa"."""
    parts = _whole(color, 255)
    for part in parts:
        if part != int(part) or not 0 <= part <= 255:
            raise ValueError(f"a part of a colour is a whole number from 0 to 255, not {part}")
    return "#" + "".join(f"{int(part):02x}" for part in (parts if parts[3] < 255 else parts[:3]))


def from_text(text):
    """Reads "#rrggbb", "#rrggbbaa", "#rgb" or "#rgba". Bytes."""
    digits = text[1:].lower()
    if text[:1] != "#" or len(digits) not in (3, 4, 6, 8) or any(d not in DIGITS for d in digits):
        raise ValueError(f"{text!r} is no colour: #rrggbb")
    if len(digits) < 6:
        digits = "".join(d + d for d in digits)
    return _whole(tuple(int(digits[i : i + 2], 16) for i in range(0, len(digits), 2)), 255)


def _whole(color, full):
    if len(color) not in (3, 4):
        raise ValueError("a colour has three parts and an opacity")
    return tuple(color) if len(color) == 4 else (*color, full)
