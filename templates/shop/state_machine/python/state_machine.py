"""Moves from state to state by a table of what is allowed. No locks.

order = StateMachine("new", {("new", "pay"): "paid", ("paid", "send"): "sent", ("new", "cancel"): "cancelled"})
"""


class StateMachine:
    def __init__(self, start, table, listener=lambda old, event, new: None):
        """`table`: (state, event) -> state. `listener(old, event, new)` hears of every change."""
        self._state = start
        self._table = table
        self._listener = listener

    def state(self):
        return self._state

    def can(self, event):
        return (self._state, event) in self._table

    def fire(self, event):
        """False: it does not fit, nothing changed."""
        if not self.can(event):
            return False
        old, self._state = self._state, self._table[self._state, event]
        self._listener(old, event, self._state)
        return True
