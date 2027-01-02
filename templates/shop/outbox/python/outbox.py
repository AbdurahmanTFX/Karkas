"""Keeps messages until their receiver has taken them, in their order, over a restart too. No locks.

A message may arrive twice: when the program stops after the receiver took it and before that was stored. It has the same number then. The
numbers begin at 1 again after a restart with nothing left: for a receiver that remembers them for longer put a mark of your own into the message.
"""
import inspect


class Outbox:
    def __init__(self, store, stored=()):
        """`store(messages)` writes the list of (id, message) that waits and raises when it cannot; `stored` is what the last run left."""
        self._store = store
        self._messages = [tuple(m) for m in stored]
        self._last = max((id for id, _ in self._messages), default=0)

    def add(self, message):
        """Its number. What `store` raises comes through: then the message was not added."""
        messages = [*self._messages, (self._last + 1, message)]
        self._store(messages)
        self._messages = messages
        self._last += 1
        return self._last

    def send(self, deliver):
        """Calls deliver(id, message) for one after the other until one is not taken (a false answer or an error, which goes on);
        how many were taken."""
        count = 0
        while self._messages and self._taken(deliver(*self._messages[0])):
            self._messages = self._messages[1:]
            count += 1
            self._store(self._messages)
        return count

    @staticmethod
    def _taken(answer):
        if inspect.iscoroutine(answer):  # true for Python, though nothing was sent
            answer.close()
            raise TypeError("deliver is async: hand over a function that sends and says whether it was taken")
        return answer

    def waiting(self):
        return len(self._messages)
