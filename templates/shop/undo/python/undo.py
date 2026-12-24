"""Goes back and forth through the states of a document. No locks.

A state is kept as it is given and must not be changed afterwards: give a copy, or a value that cannot change.
"""


class History:
    def __init__(self, first, limit=100):
        """`limit`: steps back that are possible."""
        self._limit = limit
        self._states = [first]
        self._at = 0

    def push(self, state):
        """The document changed to this."""
        self._states[self._at + 1:] = [state]
        del self._states[:-self._limit - 1]
        self._at = len(self._states) - 1

    def undo(self):
        """The state before, None when there is none."""
        return self._go(self._at - 1)

    def redo(self):
        """The state that was undone last, None when there is none."""
        return self._go(self._at + 1)

    def state(self):
        """Of now."""
        return self._states[self._at]

    def _go(self, to):
        if not 0 <= to < len(self._states):
            return None
        self._at = to
        return self._states[to]
