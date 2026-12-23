"""Turns the uneven time of frames into even steps of a simulation: the same game on a fast and on a slow machine.

for _ in range(steps.advance(seconds_of_the_frame)): world.step(dt)
draw(between(world.before, world.now, steps.blend()))
"""


class FixedStep:
    def __init__(self, dt, most=5):
        """Seconds of a step; steps after one frame at most."""
        self._dt = dt
        self._most = most
        self._behind = 0.0  # seconds that are no step yet

    def advance(self, elapsed):
        """`elapsed`: seconds since the last frame. The steps to make now."""
        self._behind += max(0, elapsed)
        steps = int(self._behind / self._dt)
        if steps > self._most:
            self._behind = 0.0
            return self._most
        self._behind = max(0.0, self._behind - steps * self._dt)
        return steps

    def blend(self):
        """0 to 1."""
        return self._behind / self._dt
