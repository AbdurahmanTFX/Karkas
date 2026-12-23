"""Hands events to those who listen to their topic, whatever a listener does meanwhile. No locks, no queue: emit() calls them."""


class EventBus:
    def __init__(self):
        self._entries = {}  # id -> (topic, listener), in the order they joined
        self._last = 0

    def on(self, topic, listener):
        """The number of the listener, for off()."""
        self._last += 1
        self._entries[self._last] = (topic, listener)
        return self._last

    def off(self, id):
        """False: nobody has this number."""
        return self._entries.pop(id, None) is not None

    def emit(self, topic, event):
        """Calls every listener of the topic; the exceptions they raised."""
        errors = []
        for id, (of, listener) in list(self._entries.items()):  # a listener may change the list
            if of != topic or id not in self._entries:
                continue
            try:
                listener(event)
            except Exception as error:
                errors.append(error)
        return errors
