"""A game with two bullets at a time."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from object_pool import ObjectPool  # noqa: E402


def clean(bullet):
    bullet["x"] = 0


pool = ObjectPool(2, make=lambda: {"x": 0}, clean=clean)
first, second = pool.take(), pool.take()
first["x"] = 90
print("a third one:", pool.take())
print("the first hit the wall and is given back:", pool.give(first), " twice:", pool.give(first))
again = pool.take()
print("the next shot is the same object:", again is first, " as new:", again)
print("made so far:", pool.size())
