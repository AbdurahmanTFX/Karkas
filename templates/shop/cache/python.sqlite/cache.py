"""Keeps what was computed for a while: at most `limit` entries, each for `ttl` seconds. In a file of SQLite: they are there after a
restart, and several processes may share them. Keys and values are what JSON can write. No locks: one thread, or one Cache a thread."""
import json
import sqlite3
import time
import weakref


class Cache:
    def __init__(self, limit, ttl=0, clock=time.time, path=":memory:"):
        """ttl 0: an entry lives until it is pushed out. `path`: the file; without one the entries end with the program."""
        self._limit = limit
        self._ttl = ttl
        self._clock = clock
        self._db = sqlite3.connect(path, isolation_level=None)
        weakref.finalize(self, self._db.close)
        self._db.execute("PRAGMA journal_mode = WAL")
        self._db.execute("CREATE TABLE IF NOT EXISTS cache (key TEXT PRIMARY KEY, value TEXT NOT NULL, until REAL, used INTEGER NOT NULL)")
        self._db.execute("CREATE INDEX IF NOT EXISTS cache_used ON cache (used)")
        self._db.execute("CREATE INDEX IF NOT EXISTS cache_until ON cache (until)")

    def get(self, key):
        """The value, None when there is none."""
        with self._change():
            found = self._db.execute("SELECT value FROM cache WHERE key = ?", (_text(key),)).fetchone()
            if found is None:
                return None
            self._db.execute("UPDATE cache SET used = (SELECT max(used) + 1 FROM cache) WHERE key = ?", (_text(key),))
        return json.loads(found[0])

    def put(self, key, value):
        with self._change():
            self._db.execute("DELETE FROM cache WHERE key = ?", (_text(key),))
            if self._limit <= 0:
                return
            too_many = self._count() - self._limit + 1  # more than one when the limit was higher in the last run
            if too_many > 0:
                self._db.execute("DELETE FROM cache WHERE key IN (SELECT key FROM cache ORDER BY used LIMIT ?)", (too_many,))
            until = self._clock() + self._ttl if self._ttl > 0 else None
            self._db.execute("INSERT INTO cache SELECT ?, ?, ?, coalesce(max(used), 0) + 1 FROM cache", (_text(key), json.dumps(value), until))

    def remove(self, key):
        """False: it was not there."""
        with self._change():
            return self._db.execute("DELETE FROM cache WHERE key = ?", (_text(key),)).rowcount > 0

    def size(self):
        """Of those whose time is not over."""
        with self._change():
            return self._count()

    def close(self):
        self._db.close()

    def _change(self):
        """One step for whoever else has the file open; what is over is gone before anything is looked at."""
        self._db.execute("BEGIN IMMEDIATE")
        self._db.execute("DELETE FROM cache WHERE until <= ?", (self._clock(),))
        return self._db  # commits at the end of its `with`, takes all back after an error

    def _count(self):
        return self._db.execute("SELECT count(*) FROM cache").fetchone()[0]


def _text(key):
    return json.dumps(key, sort_keys=True)
