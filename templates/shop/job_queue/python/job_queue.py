"""Holds jobs for workers: the urgent first, a failed one again, a lost one to somebody else. In memory, no locks."""
import heapq
import time
from collections import namedtuple

Taken = namedtuple("Taken", "id attempt job")  # attempt: 1 for the first


class JobQueue:
    def __init__(self, attempts, time_to_answer, clock=time.monotonic):
        """A job is given at most `attempts` times; a worker has `time_to_answer` seconds."""
        self._attempts = attempts
        self._time = time_to_answer
        self._clock = clock
        self._last = self._turn = 0
        self._waiting = []  # a heap of (-urgency, turn, id, attempts before, job)
        self._taken = {}  # id -> (the attempt, until when, urgency, job)
        self._dead = []

    def add(self, job, urgency=0):
        self._last += 1
        self._wait(self._last, urgency, 0, job)
        return self._last

    def take(self):
        """A Taken, None when nothing waits."""
        now = self._clock()
        for id in [id for id, (_, until, _, _) in self._taken.items() if now >= until]:
            self._again(id)
        if not self._waiting:
            return None
        urgency, _, id, before, job = heapq.heappop(self._waiting)
        self._taken[id] = (before + 1, now + self._time, -urgency, job)
        return Taken(id, before + 1, job)

    def done(self, taken):
        """False: it was given to somebody else meanwhile."""
        return self._owns(taken) and self._taken.pop(taken.id) is not None

    def failed(self, taken):
        """The job comes again, or is dead when its attempts are used up. False: it was given to somebody else meanwhile."""
        if not self._owns(taken):
            return False
        self._again(taken.id)
        return True

    def dead(self):
        """The jobs whose every attempt was used."""
        return list(self._dead)

    def size(self):
        """Waiting and taken."""
        return len(self._waiting) + len(self._taken)

    def _wait(self, id, urgency, before, job):
        self._turn += 1
        heapq.heappush(self._waiting, (-urgency, self._turn, id, before, job))

    def _again(self, id):
        attempt, _, urgency, job = self._taken.pop(id)
        if attempt < self._attempts:
            self._wait(id, urgency, attempt, job)
        else:
            self._dead.append(job)

    def _owns(self, taken):
        return taken.id in self._taken and self._taken[taken.id][0] == taken.attempt
