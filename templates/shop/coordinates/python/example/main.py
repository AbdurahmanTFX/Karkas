"""A ball of a world where y goes up, drawn in a window; a click in the window, found in a small map of the same level."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from coordinates import flip_y, from_share, to_share  # noqa: E402

WINDOW, MAP = (800, 600), (160, 120)
for height in (0, 150, 600):
    x, y = flip_y((400, height), WINDOW[1])
    print(f"the ball is {height} above the ground: draw it at {x}, {y}")
click = (600, 150)
x, y = from_share(to_share(click, WINDOW), MAP)
print(f"a click at {click[0]}, {click[1]} is at {x:.0f}, {y:.0f} of the map")
