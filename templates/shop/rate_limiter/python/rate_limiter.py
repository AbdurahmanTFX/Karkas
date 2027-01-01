"""Lets so many requests a second pass for each key (a token bucket) and says how long the others wait. No locks."""
import time

_ROUNDING = 1e-9


class RateLimiter:
    def __init__(self, rate, burst, clock=time.monotonic):
        """`rate` requests a second, `burst` at once after a rest."""
        if not (rate > 0 and burst >= 1 - _ROUNDING):  # nobody would ever pass
            raise ValueError(f"rate is more than 0 and burst at least 1, not {rate} and {burst}")
        self._rate = rate
        self._burst = burst
        self._clock = clock
        self._buckets = {}  # key -> (requests that may pass now, when that was counted)
        self._sweep_at = clock() + burst / rate

    def take(self, key):
        """0: go on; else the seconds to wait, and nothing was taken."""
        now = self._clock()
        if now >= self._sweep_at:  # a key whose bucket is full again is like one that never came
            self._buckets = {k: b for k, b in self._buckets.items() if self._left(b, now) < self._burst}
            self._sweep_at = now + self._burst / self._rate
        left = self._left(self._buckets.get(key, (self._burst, now)), now)
        passes = left >= 1 - _ROUNDING
        self._buckets[key] = (left - 1 if passes else left, now)
        return 0 if passes else (1 - left) / self._rate

    def size(self):
        """Keys that are known at the moment."""
        return len(self._buckets)

    def _left(self, bucket, now):
        left, at = bucket
        return min(self._burst, left + (now - at) * self._rate)
