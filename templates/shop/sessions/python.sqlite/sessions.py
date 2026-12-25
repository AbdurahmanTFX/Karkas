"""Remembers who is signed in by a random token, for a limited time. In a file of SQLite: a restart signs nobody out, and several processes
may share them. The file holds hashes of the tokens, so whoever reads it cannot sign in with them. A user is what JSON can write."""
import hashlib
import json
import secrets
import sqlite3
import time
import weakref


def random_token():
    return secrets.token_hex(32)


class Sessions:
    def __init__(self, idle, longest, clock=time.time, tokens=random_token, path=":memory:"):
        """A session ends `idle` seconds after its last use and `longest` seconds after it was opened. `path`: the file; without one the
        sessions end with the program."""
        self._idle = idle
        self._longest = longest
        self._clock = clock
        self._tokens = tokens
        self._db = sqlite3.connect(path, isolation_level=None)
        weakref.finalize(self, self._db.close)
        self._db.execute("PRAGMA journal_mode = WAL")
        self._db.execute("CREATE TABLE IF NOT EXISTS sessions (token TEXT PRIMARY KEY, user TEXT NOT NULL, opened REAL NOT NULL, ends REAL NOT NULL)")
        self._db.execute("CREATE INDEX IF NOT EXISTS sessions_ends ON sessions (ends)")
        self._db.execute("CREATE INDEX IF NOT EXISTS sessions_user ON sessions (user)")

    def open(self, user):
        """The token."""
        with self._change() as db:
            token = self._tokens()
            while db.execute("SELECT 1 FROM sessions WHERE token = ?", (_hash(token),)).fetchone():
                token = self._tokens()
            now = self._clock()
            db.execute("INSERT INTO sessions VALUES (?, ?, ?, ?)", (_hash(token), json.dumps(user), now, now + min(self._idle, self._longest)))
        return token

    def find(self, token):
        """The user, None when no such session is open. Counts as a use."""
        with self._change() as db:
            found = db.execute("SELECT user FROM sessions WHERE token = ?", (_hash(token),)).fetchone()
            db.execute("UPDATE sessions SET ends = min(?, opened + ?) WHERE token = ?", (self._clock() + self._idle, self._longest, _hash(token)))
        return found and json.loads(found[0])

    def close(self, token):
        with self._change() as db:
            return db.execute("DELETE FROM sessions WHERE token = ?", (_hash(token),)).rowcount > 0

    def close_all(self, user):
        """How many there were."""
        with self._change() as db:
            return db.execute("DELETE FROM sessions WHERE user = ?", (json.dumps(user),)).rowcount

    def size(self):
        with self._change() as db:
            return db.execute("SELECT count(*) FROM sessions").fetchone()[0]

    def _change(self):
        """One step for whoever else has the file open: commits at the end of its `with`. Sessions that ended are gone before it."""
        self._db.execute("BEGIN IMMEDIATE")
        self._db.execute("DELETE FROM sessions WHERE ends <= ?", (self._clock(),))
        return self._db


def _hash(token):
    return hashlib.sha256(str(token).encode()).hexdigest()
