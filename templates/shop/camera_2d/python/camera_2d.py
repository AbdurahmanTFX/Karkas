"""Says where the camera of a 2D game looks while it follows the player: rigid, with a lag or smooth.

camera = Camera2D(view=(320, 180), mode="smooth")
x, y = camera.update((player.x, player.y), dt)  # draw everything moved by (160 - x, 90 - y)
"""

import math

MODES = ("rigid", "lag", "smooth")


class Camera2D:
    def __init__(self, view=(0, 0), mode="rigid", lag=80, speed=200, half_life=0.15, change=0.3):
        """`view`: width and height of the picture. `lag`: how far behind it may be, `speed`: how fast it catches up, a second (mode lag).
        `half_life`: seconds for half of the way (mode smooth). `change`: seconds from one mode to another."""
        if half_life <= 0:
            raise ValueError("half_life must be more than 0")
        self._view = view
        self._mode = _known(mode)
        self._lag = lag
        self._speed = speed
        self._half_life = half_life
        self._change = change
        self._level = None
        self._place = None  # where it looks, without the borders of the level; None: nothing was drawn yet
        self._own = None  # where the mode alone would look
        self._rest = (0, 0)  # from there to where it looked when the mode changed
        self._left = 0  # seconds of the change
        self._new = False

    def set_mode(self, mode):
        """"rigid", "lag" or "smooth"."""
        if _known(mode) == self._mode:
            return
        self._mode = mode
        self._own = self._place
        self._new = self._place is not None

    def set_bounds(self, level):
        """(left, top, right, bottom) of the level, None: no borders. They count from the next update on."""
        if level is not None and (level[2] < level[0] or level[3] < level[1]):
            raise ValueError("a level goes from left to right and from top to bottom")
        self._level = level

    def update(self, player, dt):
        """`player`: (x, y). `dt`: seconds since the last call. The point of the world in the middle of the picture."""
        dt = max(0, dt)
        if self._place is None:
            self._own = self._place = player
            return self._inside(player)
        self._own = self._follow(player, dt)
        if self._new:
            self._rest = (self._place[0] - self._own[0], self._place[1] - self._own[1])
            self._left = self._change
            self._new = False
        self._left = max(0, self._left - dt)
        part = self._left / self._change if self._left > 0 else 0
        self._place = (self._own[0] + self._rest[0] * part, self._own[1] + self._rest[1] * part)
        return self._inside(self._place)

    def _follow(self, player, dt):
        if self._mode == "rigid":
            return player
        dx, dy = player[0] - self._own[0], player[1] - self._own[1]
        behind = 0  # the part of the way that is left
        if self._mode == "smooth":
            behind = 0.5 ** (dt / self._half_life)
        else:
            way = math.hypot(dx, dy)
            left = min(self._lag, way - self._speed * dt)
            if left > 0:
                behind = left / way
        return (player[0] - dx * behind, player[1] - dy * behind)

    def _inside(self, place):
        if self._level is None:
            return place
        left, top, right, bottom = self._level
        return (_between(place[0], left, right, self._view[0]), _between(place[1], top, bottom, self._view[1]))


def _known(mode):
    if mode not in MODES:
        raise ValueError(f"no mode {mode}: {', '.join(MODES)}")
    return mode


def _between(at, first, last, size):
    if last - first < size:
        return (first + last) / 2
    return min(max(at, first + size / 2), last - size / 2)
