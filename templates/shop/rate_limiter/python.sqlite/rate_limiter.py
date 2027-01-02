"""Lets so many requests a second pass for each key (a token bucket) and says how long the others wait. In a file of SQLite: several processes
keep to one rate together, and a restart gives nobody a new share. No locks: one thread, or one RateLimiter a thread."""
import math
import sqlite3
import time
import weakref

_ROUNDING = 1e-9


class RateLimiter:
    def __init__(self, rate, burst, clock=time.time, path=":memory:"):
        """`rate` requests a second, `burst` at once after a rest. `path`: the file; without one the limiter is for this program alone."""
        if not (rate > 0 and burst >= 1 - _ROUNDING and burst < math.inf):  # nobody would ever pass
            raise ValueError(f"rate is more than 0 and burst at least 1, not {rate} and {burst}")
        self._rate = rate
        self._burst = burst
        self._clock = clock
        self._db = sqlite3.connect(path, isolation_level=None)
        weakref.finalize(self, self._db.close)
        self._db.execute("PRAGMA journal_mode = WAL")
        # requests that may pass now, when that was counted, when there are `burst` of them again
        self._db.execute("CREATE TABLE IF NOT EXISTS buckets (key TEXT PRIMARY KEY, left REAL NOT NULL, at REAL NOT NULL, full REAL NOT NULL)")
        self._db.execute("CREATE INDEX IF NOT EXISTS buckets_full ON buckets (full)")

    def take(self, key):
        """0: go on; else the seconds to wait, and nothing was taken."""
        now = self._clock()
        with self._db:  # one step for whoever else has the file open
            self._db.execute("BEGIN IMMEDIATE")
            self._db.execute("DELETE FROM buckets WHERE full <= ?", (now,))  # a key that has rested is like one that never came
            before, at = self._db.execute("SELECT left, at FROM buckets WHERE key = ?", (key,)).fetchone() or (self._burst, now)
            left = min(self._burst, before + max(0, now - at) * self._rate)
            passes = left >= 1 - _ROUNDING
            left -= passes
            self._db.execute("INSERT OR REPLACE INTO buckets VALUES (?, ?, ?, ?)", (key, left, now, now + (self._burst - left) / self._rate))
        return 0 if passes else (1 - left) / self._rate

    def size(self):
        """Keys that are known at the moment."""
        return self._db.execute("SELECT count(*) FROM buckets").fetchone()[0]

    def close(self):
        self._db.close()
