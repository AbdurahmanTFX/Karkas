"""Holds jobs for workers: the urgent first, a failed one again, a lost one to somebody else. In a file of SQLite: a restart loses none, and
several processes may work on them. A job is what JSON can write. No locks: one thread, or one JobQueue a thread."""
import json
import sqlite3
import time
import weakref
from collections import namedtuple

Taken = namedtuple("Taken", "id attempt job")  # attempt: 1 for the first


class JobQueue:
    def __init__(self, attempts, time_to_answer, clock=time.time, path=":memory:"):
        """A job is given at most `attempts` times; a worker has `time_to_answer` seconds. `path`: the file; without one the jobs end with
        the program."""
        self._attempts = attempts
        self._time = time_to_answer
        self._clock = clock
        self._db = sqlite3.connect(path, isolation_level=None)
        weakref.finalize(self, self._db.close)
        self._db.execute("PRAGMA journal_mode = WAL")
        # until: of the worker who has it, nothing while it waits; turn: the order of those that wait and of the dead
        self._db.execute(
            "CREATE TABLE IF NOT EXISTS jobs (id INTEGER PRIMARY KEY AUTOINCREMENT, job TEXT NOT NULL, urgency REAL NOT NULL, "
            "attempt INTEGER NOT NULL DEFAULT 0, turn INTEGER NOT NULL, until REAL, dead INTEGER NOT NULL DEFAULT 0)")
        self._db.execute("CREATE INDEX IF NOT EXISTS jobs_next ON jobs (dead, until, urgency DESC, turn)")
        self._db.execute("CREATE INDEX IF NOT EXISTS jobs_turn ON jobs (turn)")

    def add(self, job, urgency=0):
        with self._change():
            return self._db.execute("INSERT INTO jobs (job, urgency, turn) VALUES (?, ?, ?)", (json.dumps(job), urgency, self._turn())).lastrowid

    def take(self):
        """A Taken, None when nothing waits."""
        with self._change():
            now = self._clock()
            for id, attempt in self._db.execute("SELECT id, attempt FROM jobs WHERE dead = 0 AND until <= ? ORDER BY until, id", (now,)).fetchall():
                self._again(id, attempt)
            found = self._db.execute(
                "SELECT id, attempt, job FROM jobs WHERE dead = 0 AND until IS NULL ORDER BY urgency DESC, turn LIMIT 1").fetchone()
            if found is None:
                return None
            id, before, job = found
            self._db.execute("UPDATE jobs SET attempt = ?, until = ? WHERE id = ?", (before + 1, now + self._time, id))
        return Taken(id, before + 1, json.loads(job))

    def done(self, taken):
        """False: it was given to somebody else meanwhile."""
        with self._change():
            return self._owns(taken) and self._db.execute("DELETE FROM jobs WHERE id = ?", (taken.id,)).rowcount > 0

    def failed(self, taken):
        """The job comes again, or is dead when its attempts are used up. False: it was given to somebody else meanwhile."""
        with self._change():
            if not self._owns(taken):
                return False
            self._again(taken.id, taken.attempt)
            return True

    def dead(self):
        """The jobs whose every attempt was used."""
        return [json.loads(job) for job, in self._db.execute("SELECT job FROM jobs WHERE dead = 1 ORDER BY turn")]

    def size(self):
        """Waiting and taken."""
        return self._db.execute("SELECT count(*) FROM jobs WHERE dead = 0").fetchone()[0]

    def close(self):
        self._db.close()

    def _change(self):
        """One step for whoever else has the file open: commits at the end of its `with`, takes all back after an error."""
        self._db.execute("BEGIN IMMEDIATE")
        return self._db

    def _turn(self):
        return self._db.execute("SELECT coalesce(max(turn), 0) + 1 FROM jobs").fetchone()[0]

    def _again(self, id, attempt):
        self._db.execute("UPDATE jobs SET until = NULL, turn = ?, dead = ? WHERE id = ?", (self._turn(), attempt >= self._attempts, id))

    def _owns(self, taken):
        return self._db.execute("SELECT 1 FROM jobs WHERE id = ? AND attempt = ? AND dead = 0 AND until IS NOT NULL",
                                (taken.id, taken.attempt)).fetchone() is not None
