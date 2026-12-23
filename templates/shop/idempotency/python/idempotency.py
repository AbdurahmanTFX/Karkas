"""Runs a request once for its key and gives the first answer to those that come again. No locks."""
import time


class Conflict(ValueError):
    """The key came with another request before."""


class Idempotency:
    def __init__(self, ttl, clock=time.monotonic):
        """An answer is kept for `ttl` seconds."""
        self._ttl = ttl
        self._clock = clock
        self._kept = {}  # key -> (request, answer, when it is forgotten)

    def run(self, key, request, call):
        """What call() returns, or returned when the key came first. `request` tells two requests apart (its text or a hash of it).

        An exception of call() goes on and is not remembered.
        """
        self._forget()
        if key in self._kept:
            before, answer, _ = self._kept[key]
            if before != request:
                raise Conflict(key)
            return answer
        answer = call()
        self._kept[key] = (request, answer, self._clock() + self._ttl)
        return answer

    def size(self):
        """Answers that are kept."""
        self._forget()
        return len(self._kept)

    def _forget(self):
        now = self._clock()
        self._kept = {key: kept for key, kept in self._kept.items() if now < kept[2]}
