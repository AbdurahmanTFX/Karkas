"""Finds the texts that hold every word of a query, the last word may be unfinished. In a file of SQLite: the index is there after a restart
and may be larger than the memory. An id is what JSON can write. No locks: one thread, or one SearchIndex a thread."""
import collections
import json
import re
import sqlite3
import weakref


class SearchIndex:
    def __init__(self, path=":memory:"):
        """`path`: the file; without one the index ends with the program."""
        self._db = sqlite3.connect(path, isolation_level=None)
        weakref.finalize(self, self._db.close)
        self._db.execute("PRAGMA journal_mode = WAL")
        self._db.execute("CREATE TABLE IF NOT EXISTS texts (n INTEGER PRIMARY KEY AUTOINCREMENT, id TEXT NOT NULL UNIQUE)")  # n: their order
        self._db.execute("CREATE TABLE IF NOT EXISTS words (word TEXT, n INTEGER, times INTEGER NOT NULL, PRIMARY KEY (word, n)) WITHOUT ROWID")
        self._db.execute("CREATE INDEX IF NOT EXISTS words_of_text ON words (n)")

    def add(self, id, text):
        """In place of an older text of this id."""
        with self._change() as db:
            self._remove(id)
            n = db.execute("INSERT INTO texts (id) VALUES (?)", (json.dumps(id),)).lastrowid
            db.executemany("INSERT INTO words VALUES (?, ?, ?)", [(word, n, times) for word, times in collections.Counter(_words(text)).items()])

    def remove(self, id):
        with self._change():
            return self._remove(id)

    def find(self, query):
        """The ids, the best first."""
        *whole, last = _words(query) or [None]
        if last is None:
            return []
        score = dict(self._db.execute("SELECT n, sum(times) FROM words WHERE word >= ? AND word < ? GROUP BY n", (last, last + "\U0010ffff")))
        for word in whole:
            times = dict(self._db.execute("SELECT n, times FROM words WHERE word = ?", (word,)))
            score = {n: before + times[n] for n, before in score.items() if n in times}
        best = sorted(score, key=lambda n: (-score[n], n))
        return [json.loads(self._db.execute("SELECT id FROM texts WHERE n = ?", (n,)).fetchone()[0]) for n in best]

    def close(self):
        self._db.close()

    def _change(self):
        """One step for whoever else has the file open: commits at the end of its `with`, takes all back after an error."""
        self._db.execute("BEGIN IMMEDIATE")
        return self._db

    def _remove(self, id):
        found = self._db.execute("SELECT n FROM texts WHERE id = ?", (json.dumps(id),)).fetchone()
        if found is None:
            return False
        self._db.execute("DELETE FROM words WHERE n = ?", found)
        self._db.execute("DELETE FROM texts WHERE n = ?", found)
        return True


def _words(text):
    return re.findall(r"[^\W_]+", text.casefold())
