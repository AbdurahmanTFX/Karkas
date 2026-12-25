"""Runs a request once for its key and gives the first answer to those that come again. In a file of SQLite: also after a restart, and also
when they come to another process. An answer is what JSON can write. No locks: one thread, or one Idempotency a thread."""
import json
import sqlite3
import time
import weakref


class Conflict(ValueError):
    """The key came with another request before."""


class Running(Conflict):
    """The first request with this key has no answer yet: another process works on it, or ended while it did.

    Nobody knows then whether it was done, so the key is refused until its time is over."""


class Idempotency:
    def __init__(self, ttl, clock=time.time, path=":memory:"):
        """An answer is kept for `ttl` seconds. `path`: the file; without one the answers end with the program."""
        self._ttl = ttl
        self._clock = clock
        self._db = sqlite3.connect(path, isolation_level=None)
        weakref.finalize(self, self._db.close)
        self._db.execute("PRAGMA journal_mode = WAL")
        self._db.execute("CREATE TABLE IF NOT EXISTS answers (key TEXT PRIMARY KEY, request TEXT NOT NULL, answer TEXT, until REAL NOT NULL)")
        self._db.execute("CREATE INDEX IF NOT EXISTS answers_until ON answers (until)")

    def run(self, key, request, call):
        """What call() returns, or returned when the key came first. `request` tells two requests apart (its text or a hash of it).

        An exception of call() goes on and is not remembered.
        """
        with self._change() as db:
            kept = db.execute("SELECT request, answer FROM answers WHERE key = ?", (key,)).fetchone()
            if kept is None:
                db.execute("INSERT INTO answers VALUES (?, ?, NULL, ?)", (key, request, self._clock() + self._ttl))
        if kept is not None:
            if kept[0] != request:
                raise Conflict(key)
            if kept[1] is None:
                raise Running(key)
            return json.loads(kept[1])
        try:
            answer = call()
            text = json.dumps(answer)
        except BaseException:
            self._db.execute("DELETE FROM answers WHERE key = ?", (key,))
            raise
        self._db.execute("INSERT OR REPLACE INTO answers VALUES (?, ?, ?, ?)", (key, request, text, self._clock() + self._ttl))
        return answer

    def size(self):
        """Answers that are kept."""
        with self._change() as db:
            return db.execute("SELECT count(*) FROM answers").fetchone()[0]

    def close(self):
        self._db.close()

    def _change(self):
        """One step for whoever else has the file open: commits at the end of its `with`. What is over is forgotten before it."""
        self._db.execute("BEGIN IMMEDIATE")
        self._db.execute("DELETE FROM answers WHERE until <= ?", (self._clock(),))
        return self._db
