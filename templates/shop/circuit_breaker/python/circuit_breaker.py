"""Stops calling a service that fails and tries it again with one call after a pause. No locks."""
import time


class CircuitBreaker:
    def __init__(self, failures, pause, clock=time.monotonic):
        """After `failures` in a row calls are refused for `pause` seconds."""
        self._limit = failures
        self._pause = pause
        self._clock = clock
        self._failed = 0  # in a row
        self._next_try = 0

    def allow(self):
        """False: do not call now."""
        if self._failed < self._limit:
            return True
        now = self._clock()
        if now < self._next_try:
            return False
        self._next_try = now + self._pause  # when the trial never answers another one follows after the same pause
        return True

    def success(self):
        """Of a call that was allowed."""
        self._failed = 0

    def failure(self):
        self._failed += 1
        if self._failed >= self._limit:
            self._next_try = self._clock() + self._pause
