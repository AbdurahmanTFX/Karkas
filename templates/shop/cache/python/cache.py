"""Keeps what was computed for a while: at most `limit` entries, each for `ttl` seconds. No locks: one thread, or a lock around it."""
import time
from collections import OrderedDict


class Cache:
    def __init__(self, limit, ttl=0, clock=time.monotonic):
        """ttl 0: an entry lives until it is pushed out."""
        self._limit = limit
        self._ttl = ttl
        self._clock = clock
        self._entries = OrderedDict()  # key -> (value, when it is over); what was used last stands last

    def get(self, key):
        """The value, None when there is none."""
        entry = self._entries.get(key)
        if entry is None:
            return None
        if self._over(entry):
            del self._entries[key]
            return None
        self._entries.move_to_end(key)
        return entry[0]

    def put(self, key, value):
        self.remove(key)
        if self._limit <= 0:
            return
        if len(self._entries) >= self._limit:
            self._drop_expired()
        if len(self._entries) >= self._limit:
            self._entries.popitem(last=False)
        self._entries[key] = (value, self._clock() + self._ttl)

    def remove(self, key):
        """False: it was not there."""
        return self._entries.pop(key, None) is not None

    def size(self):
        """Of those whose time is not over."""
        self._drop_expired()
        return len(self._entries)

    def _over(self, entry):
        return self._ttl > 0 and self._clock() >= entry[1]

    def _drop_expired(self):
        for key in [key for key, entry in self._entries.items() if self._over(entry)]:
            del self._entries[key]
