"""A player runs through a level of 1000 x 300, the picture is 320 x 180. Two seconds in each mode."""

import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from camera_2d import Camera2D  # noqa: E402

DT = 1 / 60

camera = Camera2D(view=(320, 180), lag=60, speed=100)
camera.set_bounds((0, 0, 1000, 300))
x = 0
for mode in ("rigid", "lag", "smooth"):
    camera.set_mode(mode)
    for frame in range(120):
        x += 150 * DT
        place = camera.update((x, 150), DT)
        if frame % 40 == 39:
            print(f"{mode:6}  player {x:4.0f}  camera {place[0]:4.0f}, {place[1]:.0f}")
